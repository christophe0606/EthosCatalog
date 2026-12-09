// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "SdsSession.hpp"
#include "cmsis_os2.h"
#include "nodes_impl/retinaface_image.h"
#include "sdsio_client.h"
#include "stream_init.hpp"
#include <cstring>

extern "C" {
RetinaFaceStats retinaface_last_playback_stats;
}

namespace {
constexpr uint32_t playback = SDS_FLAG_START | SDS_FLAG_PLAYBACK;
constexpr uint32_t ready = playback | SDS_FLAG_ALIVE;
constexpr uint32_t stopping = SDS_FLAG_RESET | SDS_FLAG_TERMINATE;

// Queue at least one complete 200 KiB image and its strip headers while the
// graph runs inference. USB DMA still uses the separate endpoint buffers.
alignas(32) uint8_t replay_buffer[256 * 1024];
SdsSession::Endpoint replay{"RetinaFace_In", replay_buffer, sizeof(replay_buffer)};

class PlaybackService final : public StreamRunService {
public:
    explicit PlaybackService(HardwareParams& hardware)
        : session(&replay, nullptr, 0, *hardware.run), stats_(*hardware.stats) {}

    int prepareRun() override {
        for (;;) {
            sdsExchange();
            const auto flags = sdsFlags;
            if (flags & SDS_FLAG_TERMINATE) return terminate();
            if (flags & SDS_FLAG_RESET) sdsFlagsModify(0, SDS_FLAG_RESET | SDS_FLAG_START);
            if (sdsState == SDS_STATE_STOP_DONE || !(flags & SDS_FLAG_ALIVE)) {
                sdsState = SDS_STATE_INACTIVE;
            } else {
                sdsState = SDS_STATE_CONNECTED;
                if ((flags & ready) == ready && !(flags & stopping)) {
                    const int status = session.startPattern();
                    if (status != SDS_OK) return status;
                    stats_.captured = stats_.inferred = stats_.presented = 0;
                    stats_.first_capture_tick = stats_.last_present_tick = stats_.last_timeslot = 0;
                    stats_.last_faces = stats_.max_faces = stats_.dropped = stats_.over_budget = 0;
                    stats_.max_frame_ticks = stats_.max_inference_ticks = 0;
                    stats_.source_status = stats_.pipeline_status = 0;
                    return CG_SUCCESS;
                }
                if (flags & SDS_FLAG_START) sdsFlagsModify(0, SDS_FLAG_START);
            }
            osDelay((osKernelGetTickFreq() + 19) / 20);
        }
    }

    int poll() override {
        if (sdsExchange() == SDS_ERROR_IO) return CG_BUFFER_ERROR;
        const auto flags = sdsFlags;
        return (flags & ready) != ready || (flags & stopping) ? CG_STOP_SCHEDULER : CG_SUCCESS;
    }

    int finishRun(int result) override {
        stats_.pipeline_status = result == CG_STOP_SCHEDULER ? CG_SUCCESS : result;
        // The graph workers are parked. Keep the most recent nonempty result
        // available after the host closes the stream.
        if (stats_.captured || !retinaface_last_playback_stats.captured) {
            std::memcpy(&retinaface_last_playback_stats,
                const_cast<const RetinaFaceStats*>(&stats_), sizeof(retinaface_last_playback_stats));
        }
        const int status = session.finishPattern();
        if (status != SDS_OK) return status;
        if (sdsFlags & SDS_FLAG_TERMINATE) return terminate();
        return result == CG_BUFFER_UNDERFLOW ? CG_SUCCESS : stats_.pipeline_status;
    }

    SdsSession session;

private:
    static int terminate() {
        sdsFlagsModify(0, SDS_FLAG_TERMINATE | SDS_FLAG_START);
        sdsExchange();
        return CG_STOP_SCHEDULER;
    }

    volatile RetinaFaceStats& stats_;
};
}

int retinaface_sds_init(HardwareParams& hardware)
{
    int status;
    while ((status = sdsInit(nullptr)) == SDS_ERROR_IO) {
        // SDS 3.1 can leave an open USB client after an enumeration timeout.
        status = sdsioClientUninit();
        if (status != SDS_OK) return status;
        osDelay((osKernelGetTickFreq() + 3) / 4);
    }
    if (status != SDS_OK) return status;
    static PlaybackService service(hardware);
    hardware.sds = &service.session;
    hardware.service = &service;
    return 0;
}

void retinaface_sds_uninit(HardwareParams& hardware)
{
    if (!hardware.sds) return;
    hardware.sds->close();
    sdsUninit();
}
