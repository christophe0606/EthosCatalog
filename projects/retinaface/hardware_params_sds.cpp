// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_sizes.h"

#ifdef STREAM_APP_USES_SDS
#include "hardware_params.h"

#include "sds_nodes/SdsRunService.hpp"
#include "cmsis_os2.h"
#include "nodes_impl/retinaface_image.h"
#include "retinaface_image_config.hpp"
#include "retinaface_sds_config.hpp"
#include <cstring>

#ifdef STREAM_APP_USES_SDS_PLAYBACK
extern "C" {
RetinaFaceStats retinaface_last_playback_stats;
}

SdsPictureSourceParams retinafaceReplayParams;
#else
SdsPictureSinkParams retinafaceRecordParams;
#endif

namespace {
constexpr uint32_t pictureBytes = RETINAFACE_PIXELS * sizeof(uint16_t);
alignas(32) uint8_t pictureRing[256 * 1024];
static_assert(sizeof(pictureRing) >= pictureBytes + 2 * sizeof(uint32_t));
#ifdef STREAM_APP_USES_SDS_PLAYBACK
// SDS reassembles USB transfers into one complete record within the ring.
// The picture pool is separate so the ring can refill during inference.
SdsSession::Endpoint replay{"RetinaFace_In", pictureRing, sizeof(pictureRing)};

class PlaybackService final : public SdsRunService {
public:
    PlaybackService() : SdsRunService(&replay, nullptr, 0,
        Config{50, 0, /* retryOpenFailure */ false}) {}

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
#else
// The USB worker drains the ring independently of the camera and inference pipeline.
SdsSession::Endpoint recorder{"RetinaFace_Record", pictureRing, sizeof(pictureRing)};
#endif
}

int retinaface_sds_init(HardwareParams& hardware)
{
    if (hardware.sds) return SDS_OK;
#ifdef STREAM_APP_USES_SDS_PLAYBACK
    static PlaybackService service;
#else
    static SdsRunService service(nullptr, &recorder, 1, {});
#endif
    const int status = service.init(hardware.run);
    if (status != SDS_OK) return status;
#ifdef STREAM_APP_USES_SDS_PLAYBACK
    retinafaceReplayParams = {};
    retinafaceReplayParams.pool = retinafacePicturePool;
    retinafaceReplayParams.pictureBytes = pictureBytes;
    retinafaceReplayParams.timeoutTicks = retinaface_sds_timeout_seconds * osKernelGetTickFreq();
    retinafaceReplayParams.streamHandle = &replay.stream;
    retinafaceReplayParams.stopRequested = &hardware.run->stopRequested;
    retinafaceReplayParams.format = IMAGE_FORMAT_RGB565;
    retinafaceReplayParams.width = RETINAFACE_EDGE;
    retinafaceReplayParams.height = RETINAFACE_EDGE;
    service.bind(*hardware.stats);
#else
    retinafaceRecordParams.pictureBytes = pictureBytes;
    retinafaceRecordParams.session = &service.session();
    retinafaceRecordParams.format = IMAGE_FORMAT_RGB565;
#endif
    hardware.sds = &service.session();
    hardware.service = &service;
    return 0;
}

void retinaface_sds_uninit(HardwareParams& hardware)
{
    if (!hardware.sds) return;
    static_cast<SdsRunService*>(hardware.service)->uninit();
#ifdef STREAM_APP_USES_SDS_PLAYBACK
    retinafaceReplayParams = {};
#else
    retinafaceRecordParams = {};
#endif
    hardware.sds = nullptr;
    hardware.service = nullptr;
}
#endif
