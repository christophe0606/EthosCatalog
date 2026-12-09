// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "SdsRunService.hpp"
#include "cmsis_os2.h"
#include "nodes_impl/retinaface_image.h"
#include "retinaface_sds_config.hpp"
#include <cstring>

extern "C" {
RetinaFaceStats retinaface_last_playback_stats;
}

SdsPictureSourceParams retinafaceReplayParams;

namespace {
// SDS reassembles USB transfers into one complete record within the ring.
// The picture pool is separate so the ring can refill during inference.
constexpr uint32_t pictureBytes = RETINAFACE_PIXELS * sizeof(uint16_t);
constexpr uint32_t poolBytes = SdsPictureSourceParams::poolBlockBytes(pictureBytes);
alignas(32) uint8_t replay_buffer[256 * 1024];
alignas(32) uint8_t picture_pool[poolBytes] __attribute__((section(".bss.ai_pool")));
static_assert(sizeof(replay_buffer) >= pictureBytes + 2 * sizeof(uint32_t));
SdsSession::Endpoint replay{"RetinaFace_In", replay_buffer, sizeof(replay_buffer)};

class PlaybackService final : public SdsRunService {
public:
    PlaybackService() : SdsRunService(&replay, nullptr, 0,
        Config{50, 0, /* retryOpenFailure */ false, /* checkPlaybackDuringRun */ true}) {}

    void bind(volatile RetinaFaceStats& stats) { stats_ = &stats; }

private:
    void onRunStarted() override {
        auto& stats = *stats_;
        stats.captured = stats.inferred = stats.presented = 0;
        stats.first_capture_tick = stats.last_present_tick = stats.last_timeslot = 0;
        stats.last_faces = stats.max_faces = stats.dropped = stats.over_budget = 0;
        stats.max_frame_ticks = stats.max_inference_ticks = 0;
        stats.source_status = stats.pipeline_status = 0;
    }

    void onRunFinished(int result, int) override {
        auto& stats = *stats_;
        stats.pipeline_status = result;
        // The graph workers are parked. Retain a read failure even if it
        // prevented the first frame from reaching the graph.
        if (stats.captured || result != CG_SUCCESS ||
            !retinaface_last_playback_stats.captured) {
            std::memcpy(&retinaface_last_playback_stats,
                const_cast<const RetinaFaceStats*>(&stats), sizeof(retinaface_last_playback_stats));
        }
    }

    int runResult(int result) override {
        return result == CG_BUFFER_UNDERFLOW ? CG_SUCCESS : result;
    }

    volatile RetinaFaceStats* stats_ = nullptr;
};
}

int retinaface_sds_init(HardwareParams& hardware)
{
    if (hardware.sds) return SDS_OK;
    static PlaybackService service;
    const int status = service.init(hardware.run);
    if (status != SDS_OK) return status;
    osMemoryPoolAttr_t poolAttributes{};
    poolAttributes.name = "RetinaFace picture";
    poolAttributes.mp_mem = picture_pool;
    poolAttributes.mp_size = sizeof(picture_pool);
    auto* const pool = osMemoryPoolNew(1, poolBytes, &poolAttributes);
    if (!pool) {
        service.uninit();
        return CG_MEMORY_ALLOCATION_FAILURE;
    }
    retinafaceReplayParams = {};
    retinafaceReplayParams.pool = pool;
    retinafaceReplayParams.pictureBytes = pictureBytes;
    retinafaceReplayParams.timeoutTicks = retinaface_sds_timeout_seconds * osKernelGetTickFreq();
    retinafaceReplayParams.streamHandle = &replay.stream;
    retinafaceReplayParams.stopRequested = &hardware.run->stopRequested;
    retinafaceReplayParams.statusHandlesErrors = true;
    service.bind(*hardware.stats);
    hardware.sds = &service.session();
    hardware.service = &service;
    return 0;
}

void retinaface_sds_uninit(HardwareParams& hardware)
{
    if (!hardware.sds) return;
    static_cast<SdsRunService*>(hardware.service)->uninit();
    osMemoryPoolDelete(retinafaceReplayParams.pool);
    retinafaceReplayParams = {};
    hardware.sds = nullptr;
    hardware.service = nullptr;
}
