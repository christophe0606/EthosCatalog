// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "span_app_config.hpp"
#include "demo_state.hpp"
#include "nodes_impl/SpanDisplay.hpp"
#include "nodes_impl/span_model.hpp"
#include "sdsio_client.h"
#include "stream_init.hpp"

extern "C" {
volatile SpanDemoStats spanDemoStats;
}

void SpanPlayback::fail(int32_t status) {
    int32_t expected = CG_SUCCESS;
    if (error.compare_exchange_strong(expected, status)) {
        if (status == CG_EVENT_QUEUE_FULL) ++spanDemoStats.dropped_events;
        if (status == CG_BUFFER_UNDERFLOW || status == CG_BUFFER_OVERFLOW)
            ++spanDemoStats.io_timeouts;
    }
    osThreadFlagsSet(supervisor, span::streamError);
}

namespace {
constexpr uint32_t largePictureFlag = 1;
constexpr uint32_t playbackFlags = SDS_FLAG_START | SDS_FLAG_PLAYBACK;
constexpr uint32_t readyFlags = SDS_FLAG_ALIVE | playbackFlags;
constexpr uint32_t stopFlags = SDS_FLAG_RESET | SDS_FLAG_TERMINATE;
constexpr uint32_t pollsPerSecond = 40;
constexpr uint32_t ioTimeoutSeconds = 30;
constexpr uint32_t inputBytes = 3U * span::largeGeometry.inputEdge * span::largeGeometry.inputEdge;
constexpr uint32_t outputBytes = 3U * span::largeGeometry.outputEdge() * span::largeGeometry.outputEdge();
constexpr uint32_t recordHeader = 2 * sizeof(uint32_t);

alignas(32) uint8_t replayBuffer[inputBytes + recordHeader + 1] __attribute__((section(".bss.span_frames")));
alignas(32) uint8_t recordBuffer[outputBytes + recordHeader + 1] __attribute__((section(".bss.span_frames")));
alignas(32) uint8_t inputPool[(sdsPicturePoolBlockBytes(inputBytes) + 7U) & ~7U]
    __attribute__((section(".bss.span_frames")));
std::atomic<bool> usbDataError{false};

void sdsEvent(sdsId_t, uint32_t event) {
    if (event == SDS_EVENT_ERROR_IO) usbDataError.store(true);
}

void requestPicture(SpanPlayback& playback) {
    if (!span_stream_request_picture()) playback.fail(CG_EVENT_QUEUE_FULL);
}

int runPlaylist(SpanPlayback& playback, uint32_t pollTicks) {
    uint32_t started = osKernelGetTickCount();
    uint32_t lastAlive = started;
    requestPicture(playback);
    for (;;) {
        const uint32_t events = osThreadFlagsWait(span::playbackEvents, osFlagsWaitAny, pollTicks);
        if ((events & osFlagsError) == 0) {
            if (events & span::streamError) return playback.error.load();
            if (events & span::replayFinished) return CG_SUCCESS;
            if (events & span::frameReady) {
                // Both the record and display sinks completed this frame.
                ++spanDemoStats.recorded_frames;
                const uint32_t now = osKernelGetTickCount();
                spanDemoStats.last_frame_ticks = now - started;
                started = now;
                requestPicture(playback);
            }
        } else if (events != osFlagsErrorTimeout) {
            return CG_OS_ERROR;
        }

        const int exchange = sdsExchange();
        ++spanDemoStats.control_exchanges;
        const uint32_t flags = sdsFlags;
        const uint32_t now = osKernelGetTickCount();
        if (flags & SDS_FLAG_ALIVE) lastAlive = now;
        const bool ioError = exchange == SDS_ERROR_IO || usbDataError.load();
        if (ioError || now - lastAlive >= spanDemoStats.timer_hz) {
            spanDemoStats.transport_error = ioError ? SDS_ERROR_IO : SDS_ERROR_TIMEOUT;
            return CG_BUFFER_ERROR;
        }
        if ((flags & playbackFlags) != playbackFlags || (flags & stopFlags)) return CG_SUCCESS;
    }
}

int playClip(HardwareParams& hardware, uint32_t flags, uint32_t pollTicks) {
    sdsState = SDS_STATE_START;
    const auto geometry = flags & largePictureFlag ? span::largeGeometry : span::smallGeometry;
    hardware.input_edge = geometry.inputEdge;
    spanDemoStats.input_edge = geometry.inputEdge;
    spanDemoStats.output_edge = geometry.outputEdge();
    spanDemoStats.received_frames = 0;
    spanDemoStats.reconstructed_frames = 0;
    spanDemoStats.displayed_frames = 0;
    spanDemoStats.recorded_frames = 0;
    spanDemoStats.tiles_completed = 0;
    spanDemoStats.delegate_calls = 0;
    spanDemoStats.npu_cycles = 0;
    spanDemoStats.last_timeslot = 0;
    spanDemoStats.last_processing_ticks = 0;
    spanDemoStats.last_frame_ticks = 0;
    spanDemoStats.session_ticks = 0;
    spanDemoStats.dropped_events = 0;
    spanDemoStats.io_timeouts = 0;
    spanDemoStats.transport_error = SDS_OK;
    spanDemoStats.stream_error = CG_SUCCESS;
    spanDemoStats.model_error = 0;
    spanDemoStats.lcd_error = 0;
    usbDataError.store(false);
    (void)osThreadFlagsClear(span::playbackEvents);
    SpanPlayback playback{osThreadGetId()};
    hardware.playback = &playback;

    const uint32_t sessionStarted = osKernelGetTickCount();
    const uint32_t bytesIn = 3U * geometry.inputEdge * geometry.inputEdge;
    const uint32_t bytesOut = 3U * geometry.outputEdge() * geometry.outputEdge();
    const uint32_t timeout = spanDemoStats.timer_hz * ioTimeoutSeconds;
    osMemoryPoolAttr_t poolAttr{};
    poolAttr.name = "SPAN replay frame";
    poolAttr.mp_mem = inputPool;
    poolAttr.mp_size = sizeof(inputPool);
    const auto pool = osMemoryPoolNew(1, sdsPicturePoolBlockBytes(bytesIn), &poolAttr);
    const auto replay = pool ? sdsOpen("Span_In", sdsModeRead, replayBuffer, bytesIn + recordHeader + 1) : nullptr;
    const auto record = replay ? sdsOpen("Span_Out", sdsModeWrite, recordBuffer, bytesOut + recordHeader + 1) : nullptr;

    int result = CG_MEMORY_ALLOCATION_FAILURE;
    if (replay && record) {
        appParams.replay.stream = replay;
        appParams.replay.pool = pool;
        appParams.replay.pictureBytes = bytesIn;
        appParams.replay.playback.timeoutTicks = timeout;
        appParams.record.stream = record;
        appParams.record.recordBytes = bytesOut;
        appParams.record.timeoutTicks = timeout;
        sdsState = SDS_STATE_ACTIVE;
        result = span_stream_start(hardware);
        if (result == CG_SUCCESS) {
            result = runPlaylist(playback, pollTicks);
            // Let the current tile finish before releasing borrowed buffers.
            playback.cancel.store(true);
            span_stream_stop();
        }
    } else if (pool) {
        spanDemoStats.transport_error = SDS_ERROR_IO;
        result = CG_BUFFER_ERROR;
    }

    hardware.playback = nullptr;
    sdsState = SDS_STATE_STOP_REQ;
    const int recordClose = record ? sdsClose(record) : SDS_OK;
    const int replayClose = replay ? sdsClose(replay) : SDS_OK;
    if (pool) osMemoryPoolDelete(pool);
    appParams.replay = {};
    appParams.record = {};
    const int closeStatus = recordClose != SDS_OK ? recordClose : replayClose;
    if (closeStatus != SDS_OK) spanDemoStats.transport_error = closeStatus;
    else if (usbDataError.load()) spanDemoStats.transport_error = SDS_ERROR_IO;
    spanDemoStats.stream_error = result;
    spanDemoStats.session_ticks = osKernelGetTickCount() - sessionStarted;
    sdsState = SDS_STATE_STOP_DONE;
    sdsFlagsModify(0, SDS_FLAG_START);
    return closeStatus;
}
}

extern "C" int app_main(void) {
    HardwareParams hardware{};
    spanDemoStats.timer_hz = osKernelGetTickFreq();
    spanDemoStats.startup_state = 1;
    const int initialized = hardware_params_init(&hardware);
    if (initialized) return initialized;

    const int modelStatus = span::model_init(&hardware.module);
    spanDemoStats.model_error = modelStatus;
    if (modelStatus) return modelStatus;

    spanDemoStats.startup_state = 2;
    const float *tile = nullptr;
    const int selfTest = span::startup_check(hardware.module, &tile);
    spanDemoStats.model_error = selfTest;
    if (selfTest) return selfTest;

    spanDemoStats.startup_state = 3;
    const int lcdStatus = SpanDisplay::startup(*hardware.lcd, tile);
    spanDemoStats.lcd_error = lcdStatus;
    if (lcdStatus) return lcdStatus;

    spanDemoStats.startup_state = 4;
    // Keep the control heartbeat responsive even while an event is running CPU work.
    if (osThreadSetPriority(osThreadGetId(), osPriorityAboveNormal) != osOK) {
        spanDemoStats.stream_error = CG_OS_ERROR;
        return CG_OS_ERROR;
    }
    const uint32_t ticksPerSecond = spanDemoStats.timer_hz;
    const uint32_t pollTicks = (ticksPerSecond + pollsPerSecond - 1) / pollsPerSecond;
    int result;
    while ((result = sdsInit(sdsEvent)) == SDS_ERROR_IO) {
        result = sdsioClientUninit();
        if (result != SDS_OK) {
            spanDemoStats.transport_error = result;
            return result;
        }
        osDelay((ticksPerSecond + 3) / 4);
    }
    if (result != SDS_OK) {
        spanDemoStats.transport_error = result;
        return result;
    }

    spanDemoStats.startup_state = 5;
    for (;;) {
        sdsExchange();
        ++spanDemoStats.control_exchanges;
        const uint32_t flags = sdsFlags;
        if (flags & SDS_FLAG_RESET) hardware_params_reset_board();
        if (flags & SDS_FLAG_TERMINATE) sdsFlagsModify(0, SDS_FLAG_TERMINATE | SDS_FLAG_START);
        if (sdsState == SDS_STATE_STOP_DONE || !(flags & SDS_FLAG_ALIVE)) {
            sdsState = SDS_STATE_INACTIVE;
        } else {
            sdsState = SDS_STATE_CONNECTED;
            if ((flags & readyFlags) == readyFlags && !(flags & stopFlags)) {
                result = playClip(hardware, flags, pollTicks);
                if (result != SDS_OK) return result;
            } else if (flags & SDS_FLAG_START) {
                sdsFlagsModify(0, SDS_FLAG_START);
            }
        }
        osDelay(pollTicks);
    }
}
