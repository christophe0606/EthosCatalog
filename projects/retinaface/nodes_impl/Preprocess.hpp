// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_params.h"
#include "BufferEvent.hpp"
#include "retinaface_model.hpp"
#ifdef STREAM_APP_USES_SDS_PLAYBACK
#include "StreamRunState.hpp"
#include "sds_nodes/SdsPictureSource.hpp"
#endif

class Preprocess : public StreamNode {
public:
    /** @brief Bind image resources and the shared replay state from AppParams. */
    Preprocess(EventQueue* queue, const PreprocessParams& params)
        : output_(queue), hardware_(params.hw_), pool_(params.pool)
#ifdef STREAM_APP_USES_SDS_PLAYBACK
        , run_(params.run_)
#endif
    {}

    cg_status init() final {
#ifdef STREAM_APP_USES_SDS_PLAYBACK
        if (!run_) return CG_INIT_FAILURE;
#endif
        return pool_ && hardware_->stats ? CG_SUCCESS : CG_INIT_FAILURE;
    }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
#ifdef STREAM_APP_USES_SDS_PLAYBACK
        if (port == 1) return onSdsStatus(std::move(event));
#endif
        if (port != 0) return CG_BUFFER_ERROR;
        return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB565,
                              [&](BufferPtr frame) { return handleFrame(std::move(frame)); });
    }

private:
#ifdef STREAM_APP_USES_SDS_PLAYBACK
    cg_status onSdsStatus(Event&& event) {
        if (event.event_id == SdsPictureSource::selectors[SdsPictureSource::pictureEnd]) {
            run_->endOfInput = true;
            hardware_->stats->source_status = SDS_EOS;
            return EventQueue::callSyncHandler(nodeID(), Event(kStopGraph, kNormalPriority))
                ? CG_SUCCESS : CG_BUFFER_ERROR;
        }
        if ((event.event_id == SdsPictureSource::selectors[SdsPictureSource::pictureError] ||
             event.event_id == SdsPictureSource::selectors[SdsPictureSource::pictureDropped]) &&
            event.wellFormed<int32_t>()) {
            return event.apply<int32_t>([&](int32_t error) { hardware_->stats->source_status = error; });
        }
        return CG_BUFFER_ERROR;
    }
#endif

    cg_status handleFrame(BufferPtr frame) {
        BufferPtr preview;
        const auto status = buffer::readImage(frame, IMAGE_FORMAT_RGB565,
            [&](buffer::ImageMetadata meta, const std::byte* pixels) {
                auto& stats = *hardware_->stats;
#ifdef STREAM_APP_USES_SDS_PLAYBACK
                (void)pixels;
                if (meta.width != RETINAFACE_EDGE || meta.height != RETINAFACE_EDGE ||
                    meta.stride != RETINAFACE_EDGE * 2) return CG_BUFFER_ERROR;
                if (stats.captured) {
                    constexpr uint32_t framePeriodMs = 100;
                    const uint32_t interval = meta.timeslot - stats.last_timeslot;
                    if (!interval || interval > INT32_MAX || interval % framePeriodMs) return CG_BUFFER_ERROR;
                    stats.dropped += interval / framePeriodMs - 1;
                }
                stats.last_timeslot = meta.timeslot;
                stats.source_status = RETINAFACE_PIXELS * sizeof(uint16_t);
#else
                if (meta.width != 640 || meta.height != 480 || meta.stride != 640 * 2) return CG_BUFFER_ERROR;
                preview = stream_buffer::allocate(pool_, sizeof(meta) + RETINAFACE_PIXELS * sizeof(uint16_t));
                if (!preview) return CG_MEMORY_ALLOCATION_FAILURE;
                const auto converted = buffer::writeBuffer(preview, [&](std::byte* dest, uint32_t) {
                    retinaface_camera_letterbox(reinterpret_cast<const uint16_t*>(pixels),
                                               reinterpret_cast<uint16_t*>(dest + sizeof(meta)));
                    meta.width = meta.height = RETINAFACE_EDGE;
                    meta.stride = RETINAFACE_EDGE * 2;
                    std::memcpy(dest, &meta, sizeof(meta));
                    return CG_SUCCESS;
                });
                if (converted != CG_SUCCESS) return converted;
                stats.source_status = 0;
#endif
                if (!stats.captured) stats.first_capture_tick = meta.captureTick;
                ++stats.captured;
                return CG_SUCCESS;
            });
        if (status != CG_SUCCESS) return status;
#ifdef STREAM_APP_USES_SDS_PLAYBACK
        preview = std::move(frame);
#else
        frame.reset();  // Return the camera DMA buffer before invoking inference.
#endif
        return output_.postImage(IMAGE_FORMAT_RGB565, std::move(preview));
    }

    buffer::Output output_;
    HardwareParams *hardware_;
    osMemoryPoolId_t pool_;
#ifdef STREAM_APP_USES_SDS_PLAYBACK
    StreamRunState* const run_;
#endif
};
