// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"
#include "app_sizes.h"
#ifdef STREAM_APP_USES_SDS_SESSION
#include "SdsSession.hpp"
#include "nodes_impl/waveform_display.hpp"
#include "sdsio_client.h"
#include "stream_init.hpp"
#include <cstdio>
#include <iterator>

namespace {
#ifdef STREAM_APP_USES_SDS_PLAYBACK
alignas(32) uint8_t replayBuffer[16384];
SdsSession::Endpoint replay{"Dtln_In", replayBuffer, sizeof(replayBuffer)};
#endif
#ifdef STREAM_APP_USES_SDS_RECORDER
alignas(32) uint8_t recordBuffer[16384];
SdsSession::Endpoint recorders[]{{"Dtln_Out", recordBuffer, sizeof(recordBuffer)}};
#endif

class DtlnSdsHardware final : public StreamRunService {
public:
    DtlnSdsHardware(StreamRunState& run, SdsSession::Endpoint* input,
                    SdsSession::Endpoint* outputs, size_t outputCount)
        : session(input, outputs, outputCount, run) {}

    void bind(HardwareParams& hardware) { hardware_ = &hardware; }

    int prepareRun() override {
        for (;;) {
            const uint32_t flags = exchange();
            if (flags & SDS_FLAG_RESET) hardware_params_reset_board();
            if (flags & SDS_FLAG_TERMINATE) return terminate();
            if (sdsState == SDS_STATE_STOP_DONE || !(flags & SDS_FLAG_ALIVE)) {
                sdsState = SDS_STATE_INACTIVE;
            } else {
                sdsState = SDS_STATE_CONNECTED;
                if (flags & SDS_FLAG_START) {
                    const bool playbackRequested = (flags & SDS_FLAG_PLAYBACK) != 0;
                    if (playbackRequested == session.hasPlayback()) {
                        const int result = session.startPattern();
                        if (result == SDS_OK) {
                            *hardware_->stats = {};
                            hardware_->run->timing.budgetTicks = uint64_t{osKernelGetSysTimerFreq()} *
                                DTLN_AUDIO_HOP_SAMPLES / DTLN_AUDIO_SAMPLE_RATE;
                            return CG_SUCCESS;
                        }
                        const int close = session.finishPattern(dtln::waveform::talkFlags);
                        if (close != SDS_OK) return close;
                    } else {
                        sdsFlagsModify(0, SDS_FLAG_START);
                    }
                }
            }
            osDelay((osKernelGetTickFreq() + 9) / 10);
        }
    }

    int poll() override {
        const uint32_t flags = exchange();
        constexpr uint32_t running = SDS_FLAG_ALIVE | SDS_FLAG_START;
        if (transportError_) return CG_BUFFER_ERROR;
        return (flags & running) != running || (flags & (SDS_FLAG_RESET | SDS_FLAG_TERMINATE))
            ? CG_STOP_SCHEDULER : CG_SUCCESS;
    }

    int finishRun(int result) override {
        const int close = session.finishPattern(dtln::waveform::talkFlags);
        const auto& stats = *hardware_->stats;
        const auto& timing = hardware_->run->timing;
        printf("DTLN SDS playback result=%d close=%d hops=%lu last_timeslot=%lu\n",
               result == CG_STOP_SCHEDULER ? CG_SUCCESS : result, close,
               static_cast<unsigned long>(stats.stage2_calls),
               static_cast<unsigned long>(session.timing().timeslot));
        printf("DTLN SDS timing max_hop_ticks=%lu budget_ticks=%lu deadline_misses=%lu lcd_frames=%lu lcd_error=%ld\n",
               static_cast<unsigned long>(timing.maxTicks), static_cast<unsigned long>(timing.budgetTicks),
               static_cast<unsigned long>(timing.deadlineMisses), static_cast<unsigned long>(stats.lcd_frames),
               static_cast<long>(stats.lcd_error));
        if (stats.speaker_error) {
            printf("DTLN speaker error=%ld\n", static_cast<long>(stats.speaker_error));
            hardware_params_uninit_speaker(hardware_);
            hardware_params_init_speaker(hardware_);
        }
        if (sdsFlags & SDS_FLAG_RESET) hardware_params_reset_board();
        if (close != SDS_OK) return close;
        if (sdsFlags & SDS_FLAG_TERMINATE) return terminate();
        if (result == CG_INIT_FAILURE || result == CG_MEMORY_ALLOCATION_FAILURE || result == CG_RESUME_FAILURE) {
            return result;
        }
        return CG_SUCCESS;
    }

    SdsSession session;
    DtlnPlaybackMetadata playback;

private:
    uint32_t exchange() {
        transportError_ = sdsExchange() == SDS_ERROR_IO;
        const uint32_t flags = sdsFlags;
        playback.flags.store(flags);
        return flags;
    }

    int terminate() {
        sdsFlagsModify(0, SDS_FLAG_TERMINATE | SDS_FLAG_START);
        sdsExchange();
        return CG_STOP_SCHEDULER;
    }

    HardwareParams* hardware_ = nullptr;
    bool transportError_ = false;
};
}

int hardware_params_init_sds(HardwareParams& params)
{
    if (!params.run) return SDS_ERROR_PARAMETER;
    if (params.sds) return SDS_OK;

    int error;
    while ((error = sdsInit(nullptr)) == SDS_ERROR_IO) {
        // SDS 3.1 may leave the USB client open after an enumeration timeout.
        error = sdsioClientUninit();
        if (error != SDS_OK) return error;
        osDelay((osKernelGetTickFreq() + 3) / 4);
    }
    if (error != SDS_OK) return error;

    static DtlnSdsHardware hardware(*params.run,
#ifdef STREAM_APP_USES_SDS_PLAYBACK
        &replay,
#else
        nullptr,
#endif
#ifdef STREAM_APP_USES_SDS_RECORDER
        recorders, std::size(recorders)
#else
        nullptr, 0
#endif
    );
    hardware.bind(params);
    params.sds = &hardware.session;
    params.playback = &hardware.playback;
    params.streamService = &hardware;
    return SDS_OK;
}

void hardware_params_uninit_sds(HardwareParams& params)
{
    if (!params.sds) return;
    params.sds->close();
    sdsUninit();
}
#endif
