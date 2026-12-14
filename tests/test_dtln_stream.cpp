// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_config.hpp"
#include "stream_platform_config.hpp"
#include "stream_runtime_init.hpp"
#include "DtlnMethod.hpp"
#include "peripherals.hpp"
#include "scheduler_app.h"
#include "sds_nodes/SdsSession.hpp"
#include "stream_init.hpp"
#include "waveform_display.hpp"
#include <array>
#include <cassert>
#include <chrono>
#include <complex>
#include <cstdio>
#include <fstream>
#include <limits>
#include <thread>
#include "arm_math.h"

uint32_t osEventFlagsWait(osEventFlagsId_t& event, uint32_t mask, uint32_t, uint32_t timeout) {
    const auto flags = event.wait(mask, true, timeout);
    return flags ? flags : osFlagsError;
}

uint32_t osEventFlagsSet(osEventFlagsId_t& event, uint32_t mask) {
    event.post(mask);
    return mask;
}

// Independent radix-two host FFT checks production packing/masking/inverse
// and generated scheduling. CMSIS-DSP numerical accuracy needs the board.
void arm_rfft_fast_f32(const arm_rfft_fast_instance_f32* fft, float* input,
                        float* output, uint8_t inverse) {
    const unsigned n = fft->length;
    std::vector<std::complex<double>> values(n);
    if (inverse) {
        values[0] = input[0];
        values[n / 2] = input[1];
        for (unsigned i = 1; i < n / 2; ++i) {
            values[i] = {input[2 * i], input[2 * i + 1]};
            values[n - i] = std::conj(values[i]);
        }
    } else {
        for (unsigned i = 0; i < n; ++i) values[i] = input[i];
    }
    for (unsigned i = 1, j = 0; i < n; ++i) {
        unsigned bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(values[i], values[j]);
    }
    for (unsigned size = 2; size <= n; size <<= 1) {
        const double angle = (inverse ? 1 : -1) * 6.28318530717958647692 / size;
        const std::complex<double> step{std::cos(angle), std::sin(angle)};
        for (unsigned base = 0; base < n; base += size) {
            std::complex<double> phase{1, 0};
            for (unsigned j = 0; j < size / 2; ++j) {
                const auto a = values[base + j], b = values[base + j + size / 2] * phase;
                values[base + j] = a + b;
                values[base + j + size / 2] = a - b;
                phase *= step;
            }
        }
    }
    if (inverse) {
        for (unsigned i = 0; i < n; ++i) output[i] = float(values[i].real() / n);
    } else {
        output[0] = float(values[0].real());
        output[1] = float(values[n / 2].real());
        for (unsigned i = 1; i < n / 2; ++i) {
            output[2 * i] = float(values[i].real());
            output[2 * i + 1] = float(values[i].imag());
        }
    }
    // Real CMSIS-DSP fast RFFT is destructive. Poison input after observing
    // its values to detect a shared time-window branch passed directly to it.
    std::fill(input, input + n, 99.0f);
}
extern "C" void fft_forward(arm_rfft_fast_instance_f32* fft, float* in, float* out) {
    arm_rfft_fast_f32(fft, in, out, 0);
}
static uint32_t calls[2]{};
static bool inject_nan;
constexpr size_t hop = DTLN_AUDIO_HOP_SAMPLES;
constexpr size_t delay = DTLN_AUDIO_FRAME_SAMPLES - hop;
using StereoHop = std::array<float, 2 * hop>;
using MonoHop = std::array<float, hop>;
static std::vector<StereoHop> inputRecords;
static std::vector<MonoHop> outputRecords;
using SpeakerBlock = std::array<int16_t, DtlnSpeaker::blockFrames>;
static std::vector<SpeakerBlock> speakerRecords;
static size_t nextRecord;
static StreamRunState run;
static DtlnPlaybackMetadata playback;
static uint16_t lcdFrames[2][LCD_PIXELS];
static DtlnLcd lcd{{lcdFrames[0], lcdFrames[1]}};
static DtlnSpeaker speaker{};
static std::thread::id dataflowThread;
static unsigned lcdPresents;
static unsigned firstCaptionWidth, lastCaptionWidth;
static uint32_t replayFlags;
static unsigned speakerDrains;
static unsigned audibleSpeakerDrains;
static bool speakerMuted = true;
extern uint8_t stream_app_buf0[], stream_app_buf1[], stream_app_buf2[];
extern uint8_t stream_app_buf3[], stream_app_buf4[], stream_app_buf5[];
static const std::array fifoStorage{stream_app_buf0, stream_app_buf1, stream_app_buf2,
                                    stream_app_buf3, stream_app_buf4, stream_app_buf5};
static uint32_t runtimeEventsOnFirstRead;
static bool sdsStopOnFirstRead;
static bool finishOnFirstRead;
static unsigned eofReads;
static sdsId_t replayHandle;
static sdsId_t recordHandle;
static unsigned opened, closed;
static unsigned expectedClipsOnThread;
static unsigned expectedClipsOnEventThread;
static unsigned clipsOnThread;
static unsigned clipsOnEventThread;
volatile uint32_t sdsFlags;
volatile uint32_t sdsState;

extern "C" int32_t sdsExchange() { return SDS_OK; }

extern "C" void sdsFlagsModify(uint32_t set, uint32_t clear) {
    sdsFlags = (sdsFlags | set) & ~clear;
}

extern "C" sdsId_t sdsOpen(const char* name, sdsMode_t mode, void*, uint32_t) {
    if (opened++ == 0) {
        assert(mode == sdsModeRead && std::strcmp(name, "Dtln_In") == 0);
        return replayHandle;
    }
    assert(opened == 2 && mode == sdsModeWrite && std::strcmp(name, "Dtln_Out") == 0);
    return recordHandle;
}

extern "C" int32_t sdsClose(sdsId_t id) {
    assert(closed < 2 && id == (closed == 0 ? recordHandle : replayHandle));
    ++closed;
    return SDS_OK;
}

extern "C" int32_t sdsRead(sdsId_t id, uint32_t* slot, void* output, uint32_t bytes) {
    assert(id == replayHandle && bytes == sizeof(StereoHop));
    if (nextRecord == 0) {
        assert(!speakerMuted);
        static thread_local unsigned clips;
        clipsOnThread = ++clips;
        dataflowThread = std::this_thread::get_id();
        cg_streamEvent.post(runtimeEventsOnFirstRead);
        if (expectedClipsOnThread) {
            for (const auto* buffer : fifoStorage) assert(buffer[0] == 0);
        }
    }
    if (nextRecord == 1) {
        sdsFlags = sdsFlags | replayFlags; // Step flags arrive after the first hop.
        playback.flags.store(sdsFlags);
    }
    if (nextRecord == inputRecords.size()) {
        ++eofReads;
        return SDS_EOS;
    }
    *slot = uint32_t(nextRecord * 8);
    std::memcpy(output, inputRecords[nextRecord++].data(), bytes);
    if (sdsStopOnFirstRead) stream_request_pause();
    if (finishOnFirstRead) assert(stream_request_finish());
    return int32_t(bytes);
}

extern "C" int32_t sdsWrite(sdsId_t id, uint32_t slot, const void* input, uint32_t bytes) {
    assert(id == recordHandle && bytes == sizeof(MonoHop));
    assert(slot == outputRecords.size() * 8);
    assert(osKernelGetTickCount() == outputRecords.size() * 8);
    outputRecords.emplace_back();
    std::memcpy(outputRecords.back().data(), input, bytes);
    test_rtos::tick += 2; // Processing time independent of source pacing.
    return int32_t(bytes);
}


extern "C" int lcd_present(uint16_t* frame) {
    assert(std::this_thread::get_id() != dataflowThread);
    assert(frame == lcd.frames[lcd.front ^ 1U]);
    assert(frame[0] == 0x0863);
    lastCaptionWidth = 0;
    for (unsigned x = 32; x < DtlnLcd::width; ++x) {
        const auto* bottom = frame + x * DtlnLcd::height;
        if (std::find(bottom, bottom + 29, 0xffff) != bottom + 29) lastCaptionWidth = x - 32 + 1;
    }
    if (lcdPresents++ == 0) {
        firstCaptionWidth = lastCaptionWidth;
        static thread_local unsigned clips;
        clipsOnEventThread = ++clips;
    }
    return 0;
}

extern "C" int devkit_e8_audio_write(const int16_t* samples, unsigned frames) {
    assert(!speakerMuted);
    assert(frames == SpeakerBlock{}.size());
    std::copy_n(samples, frames, speakerRecords.emplace_back().begin());
    return 0;
}

extern "C" int devkit_e8_audio_drain(unsigned timeoutMs) {
    assert(timeoutMs == 200);
    ++speakerDrains;
    if (!speakerMuted) ++audibleSpeakerDrains;
    return 0;
}

extern "C" int devkit_e8_audio_set_muted(bool muted) {
    speakerMuted = muted;
    return 0;
}

static float inputSample(int index, size_t channel) {
    if (index < 0) return 0.0f;
    return inputRecords[index / hop][2 * (index % hop) + channel];
}

extern "C" int dtln_forward(unsigned stage, const float* signal, const float* state,
                            const float* reference, float* output, float* next,
                            DtlnForwardTiming* timing) {
    assert(stage == 1 || stage == 2);
    assert(state[0] == float(calls[stage - 1]));
    ++calls[stage - 1];
    const unsigned size = stage == 1 ? 257 : 512;
    if (stage == 2 && !inject_nan) {
        for (unsigned i = 0; i < size; ++i) {
            const int index = int((calls[1] - 1) * hop + i) - int(delay);
            assert(std::fabs(reference[i] - inputSample(index, 1)) < 1e-7f);
        }
    }
    for (unsigned i = 0; i < size; ++i) {
        assert(std::isfinite(signal[i]) && std::isfinite(reference[i]));
        output[i] = stage == 1 ? 1.0f : 0.25f * signal[i];
    }
    for (unsigned i = 0; i < 512; ++i) next[i] = state[i] + 1.0f;
    *timing = {100, 90};
    if (inject_nan) output[0] = std::numeric_limits<float>::quiet_NaN();
    return 0;
}
static void runGraph(uint32_t runtimeEvents = 0, bool sdsStop = false,
                     uint32_t flags = 0, unsigned expectedCaptionWidth = 0, bool finishEarly = false) {
    calls[0] = calls[1] = 0;
    nextRecord = 0;
    // POSIX retains the event objects across runs. RTX allocates fresh flags on startup.
    if (!expectedClipsOnThread) {
        cg_streamEvent.clear(UINT32_MAX);
        cg_streamReplyEvent.clear(UINT32_MAX);
    }
    if (expectedClipsOnThread) {
        for (auto* buffer : fifoStorage) buffer[0] = 0xa5;
    }
    runtimeEventsOnFirstRead = runtimeEvents;
    sdsStopOnFirstRead = sdsStop;
    finishOnFirstRead = finishEarly;
    eofReads = 0;
    sdsFlags = SDS_FLAG_START | SDS_FLAG_PLAYBACK;
    playback.flags.store(sdsFlags);
    replayFlags = flags;
    test_rtos::tick = 0;
    outputRecords.clear();
    speakerRecords.clear();
    speakerDrains = 0;
    audibleSpeakerDrains = 0;
    lcdPresents = 0;
    static std::array<char, 4> handles;
    const size_t handleIndex = (expectedClipsOnThread % 2) * 2;
    replayHandle = &handles[handleIndex];
    recordHandle = &handles[handleIndex + 1];
    opened = closed = 0;
    static std::array<char, 2> buffers;
    static SdsSession::Endpoint replay{"Dtln_In", &buffers[0], 1};
    static SdsSession::Endpoint recorder{"Dtln_Out", &buffers[1], 1};
    static SdsSession session(&replay, &recorder, 1, run);
    assert(session.startPattern() == SDS_OK && opened == 2 && sdsState == SDS_STATE_ACTIVE);
    static StreamStats stats;
    stats = {};
    static const HardwareParams hardware{&stats, &lcd, &speaker, &session, &run, &playback, nullptr};
    static const StreamApplication app{
        [](void* queue) { return init_scheduler_app(queue, &appParams); },
        free_scheduler_app, scheduler_app, reset_fifos_scheduler_app,
        [](int32_t id) -> void* { return get_scheduler_app_node(id); },
        STREAM_APP_NB_IDENTIFIED_NODES, STREAM_APP_SCHED_LEN, &run
    };
    app_params_set_hardware(&hardware);
    app_params_set_run_state(&run);
    const auto expected = (runtimeEvents & STREAM_PAUSE_EVENT) && !(runtimeEvents & STREAM_DONE_EVENT)
        ? CG_PAUSED_SCHEDULER : CG_STOP_SCHEDULER;
    assert((expectedClipsOnThread ? stream_reset_and_resume() : stream_configure_and_start(app)) == CG_SUCCESS);
    assert(stream_wait_for_app() == expected);
    if (runtimeEvents) stream_free_all();
    assert(session.finishPattern() == SDS_OK && closed == 2 && sdsState == SDS_STATE_STOP_DONE);
    assert(speakerMuted);
    assert(clipsOnThread == expectedClipsOnThread + 1);
    if (runtimeEvents || sdsStop) {
        assert(nextRecord == 1 && calls[0] == 0 && calls[1] == 0);
        assert(outputRecords.empty());
        assert(audibleSpeakerDrains == 0);
        if (!runtimeEvents) ++expectedClipsOnThread;
        return;
    }
    ++expectedClipsOnThread;
    assert(eofReads == (finishEarly ? 0 : 1));
    assert(clipsOnEventThread == ++expectedClipsOnEventThread);
    assert(speakerDrains == 1 && audibleSpeakerDrains == 1);
    assert(outputRecords.size() == inputRecords.size());
    assert(!stats.lcd_error && stats.lcd_frames == lcdPresents && lcdPresents >= (inputRecords.empty() ? 1 : 2));
    assert(firstCaptionWidth == 0 && lastCaptionWidth == expectedCaptionWidth);
    assert(stats.stage1_calls == inputRecords.size() && stats.stage2_calls == inputRecords.size());
    // Unity mask, inverse FFT and one-quarter gain overlap-add to the input.
    for (size_t frame = 0; frame < outputRecords.size(); ++frame) {
        for (size_t i = 0; i < hop; ++i) {
            const int index = int(frame * hop + i) - int(delay);
            assert(std::fabs(outputRecords[frame][i] - inputSample(index, 0)) < 1e-6f);
        }
    }
    constexpr size_t blockFrames = DtlnSpeaker::blockFrames;
    const size_t sampleCount = outputRecords.size() * hop;
    assert(speakerRecords.size() == (sampleCount + blockFrames - 1) / blockFrames);
    for (size_t i = 0; i < speakerRecords.size() * blockFrames; ++i) {
        const float sample = i < sampleCount ? outputRecords[i / hop][i % hop] : 0.0f;
        const auto expected = static_cast<int16_t>(std::clamp(sample, -1.0f, 32767.0f / 32768.0f) * 32768.0f);
        assert(speakerRecords[i / blockFrames][i % blockFrames] == expected);
    }
}

static void loadReplay(const char* name) {
    std::ifstream file(name, std::ios::binary);
    assert(file);
    inputRecords.clear();
    while (file.peek() != std::char_traits<char>::eof()) {
        uint32_t header[2];
        assert(file.read(reinterpret_cast<char*>(header), sizeof(header)));
        assert(header[0] == inputRecords.size() * 8 && header[1] == sizeof(StereoHop));
        inputRecords.emplace_back();
        assert(file.read(reinterpret_cast<char*>(inputRecords.back().data()), sizeof(StereoHop)));
    }
    assert(!inputRecords.empty());
}

static void exerciseCommonRunner()
{
    static unsigned initialized, released, fifoResets;
    static std::thread::id worker;
    const StreamApplication app{
        [](void*) -> int { ++initialized; return CG_SUCCESS; },
        [] { ++released; },
        [](int* error) -> uint32_t {
            if (worker != std::thread::id{}) assert(worker == std::this_thread::get_id());
            worker = std::this_thread::get_id();
            *error = CG_STOP_SCHEDULER;
            return 0;
        },
        [](int all) { assert(all == 1); ++fifoResets; }, nullptr, 0, 1
    };
    cg_streamEvent.clear(UINT32_MAX);
    cg_streamReplyEvent.clear(UINT32_MAX);
    assert(stream_run_app(app) == CG_SUCCESS && initialized == 1 && released == 1 && fifoResets == 0);

    class TwoRuns final : public StreamRunService {
    public:
        int prepareRun() override { return completed < 2 ? CG_SUCCESS : CG_STOP_SCHEDULER; }
        int poll() override { return CG_SUCCESS; }
        int finishRun(int result) override {
            assert(result == CG_STOP_SCHEDULER);
            ++completed;
            return CG_SUCCESS;
        }
        unsigned completed = 0;
    } service;
    worker = {};
    cg_streamEvent.clear(UINT32_MAX);
    cg_streamReplyEvent.clear(UINT32_MAX);
    assert(stream_run_app(app, &service) == CG_SUCCESS);
    assert(service.completed == 2 && initialized == 2 && released == 2 && fifoResets == 1);

    class StopEventGraph final : public StreamRunService {
    public:
        int prepareRun() override { return CG_SUCCESS; }
        int poll() override { return CG_STOP_SCHEDULER; }
        int finishRun(int result) override {
            assert(result == CG_STOP_SCHEDULER);
            return CG_STOP_SCHEDULER;
        }
    } stopEventGraph;
    auto eventApp = app;
    eventApp.scheduleLength = 0;
    worker = {};
    cg_streamEvent.clear(UINT32_MAX);
    cg_streamReplyEvent.clear(UINT32_MAX);
    assert(stream_run_app(eventApp, &stopEventGraph) == CG_SUCCESS);
    assert(initialized == 3 && released == 3);
}

static void exerciseRunnerErrors()
{
    using namespace arm_cmsis_stream;

    static class FailingNode final : public NodeBase, public ContextSwitch {
    public:
        int run() override { return CG_BUFFER_UNDERFLOW; }
        cg_status processEvent(int, Event&&) override { return CG_BUFFER_ERROR; }
        int pause() override {
            // Delay the acknowledgement so the supervisor sees the scheduler
            // pause before the event worker is able to publish the error.
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            return CG_SUCCESS;
        }
        int resume() override { return CG_SUCCESS; }
    } node;
    static auto identified = createStreamNode(node);

    StreamApplication app{
        [](void*) -> int { return CG_SUCCESS; },
        [] {},
        [](int* error) -> uint32_t { *error = node.run(); return 0; },
        [](int) {}, nullptr, 0, 1
    };
    cg_streamEvent.clear(UINT32_MAX);
    cg_streamReplyEvent.clear(UINT32_MAX);
    assert(stream_run_app(app) == CG_BUFFER_UNDERFLOW);

    app.init = [](void* queue) -> int {
        auto& events = *static_cast<EventQueue*>(queue);
        return events.push(LocalDestination{&node, 0}, Event(kDo, kNormalPriority))
            ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
    };
    app.scheduler = [](int* error) -> uint32_t {
        const auto flags = osEventFlagsWait(cg_streamEvent, STREAM_PAUSE_EVENT,
                                            osFlagsWaitAny, 1000);
        *error = flags == STREAM_PAUSE_EVENT ? CG_PAUSED_SCHEDULER : CG_OS_ERROR;
        return 0;
    };
    app.getNode = [](int32_t) -> void* { return &identified; };
    app.identifiedNodes = 1;
    cg_streamEvent.clear(UINT32_MAX);
    cg_streamReplyEvent.clear(UINT32_MAX);
    assert(stream_run_app(app) == CG_BUFFER_ERROR);

    app.scheduler = [](int* error) -> uint32_t { *error = CG_STOP_SCHEDULER; return 0; };
    app.scheduleLength = 0;
    cg_streamEvent.clear(UINT32_MAX);
    cg_streamReplyEvent.clear(UINT32_MAX);
    assert(stream_run_app(app) == CG_BUFFER_ERROR);
}

int main(int argc, char** argv) {
    inputRecords.resize(13);
    for (size_t frame = 0; frame < inputRecords.size(); ++frame) {
        for (size_t i = 0; i < hop; ++i) {
            inputRecords[frame][2 * i] = float(i % 5) / 50.0f;
            inputRecords[frame][2 * i + 1] = -float((frame + i) % 7) / 60.0f;
        }
    }
    runGraph(STREAM_PAUSE_EVENT);
    runGraph(STREAM_DONE_EVENT);
    runGraph(STREAM_DONE_EVENT | STREAM_PAUSE_EVENT);
    runGraph(STREAM_PAUSE_EVENT, true);
    runGraph(0, true);
    using namespace dtln::waveform;
    runGraph(0, false, farEndFlag, 82);
    runGraph(0, false, nearEndFlag, 94);
    runGraph(0, false, doubleTalkFlag, 130);
    runGraph(0, false, farEndFlag | nearEndFlag);
    for (int i = 1; i < argc; ++i) {
        loadReplay(argv[i]);
        runGraph();
        printf("Verified %s, %zu SDS hops\n", argv[i], outputRecords.size());
    }
    inputRecords.resize(1);
    runGraph(0, false, 0, 0, true);
    // An immediate EOS must not pause dataflow ahead of the event thread's resume acknowledgement.
    inputRecords.clear();
    runGraph();
    stream_free_all();
    free_scheduler_app(); // The previous graph's allocations are already cleared.
    exerciseCommonRunner();
    exerciseRunnerErrors();
    // Fast-math-safe finite guard must reject a bad model before the DSP.
    calls[0] = 0;
    StreamStats stats{};
    HardwareParams hardware{&stats, &lcd, &speaker, nullptr, nullptr, nullptr, nullptr};
    float a[257]{}, b[257]{}, result[257]{};
    arm_cmsis_stream::FIFO<float,257,1,0> fa(a), fb(b), fo(result);
    DtlnMethod<float,257,float,257,float,257> method(fa, fb, fo, {hardware, 1});
    assert(method.init() == CG_SUCCESS);
    assert(method.run() == CG_SUCCESS);
    auto identified = createStreamNode(method);
    assert(identified.state_reset_intf);
    identified.state_reset_intf->reset(identified.obj);
    calls[0] = 0;
    inject_nan = true;
    assert(method.run() == -511);
    printf("DTLN SDS scheduler PASS, worker reuse, empty clip, runtime and SDS stop, signal processing, LCD and speaker routing\n");
}
