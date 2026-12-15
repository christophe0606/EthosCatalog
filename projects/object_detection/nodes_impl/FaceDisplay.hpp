// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "stream_types.h"
#ifdef __cplusplus
extern "C" {
#endif
void face_render(uint16_t *lcd,const uint8_t *rgb,const FaceBox *boxes,uint32_t count);
#ifdef __cplusplus
}
#ifndef DETECTION_HOST_TEST
#include "DetectionEvent.hpp"
#include "board_nodes.h"

class FaceDisplay : public StreamNode {
public:
    FaceDisplay(EventQueue* queue, const FaceDisplayParams& params)
        : nextFrame_(queue), hardware_(params.hw_), periodMs_(params.period_ms) {}

    void subscribe(int, StreamNode& dst, int port) final { nextFrame_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port == 0) {
            return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB888,
                                  [&](BufferPtr frame) { return holdPreview(std::move(frame)); });
        }
        if (port == 1) {
            const auto status = detection::receiveBoxes(std::move(event),
                [&](uint32_t sequence, uint32_t count, const ScoredBox* boxes) {
                    return present(sequence, count, boxes);
                });
            preview_.reset();
            return status == CG_SUCCESS ? nextFrame_.post(kDo) : status;
        }
        return CG_BUFFER_ERROR;
    }

private:
    cg_status holdPreview(BufferPtr frame) {
        if (preview_) return CG_BUFFER_ERROR;
        const auto status = buffer::readImage(frame, IMAGE_FORMAT_RGB888, [](const buffer::ImageMetadata& meta, const std::byte*) {
            return meta.width == 192 && meta.height == 192 && meta.stride == 192 * 3 ? CG_SUCCESS : CG_BUFFER_ERROR;
        });
        if (status == CG_SUCCESS) preview_ = std::move(frame);
        return status;
    }

    cg_status present(uint32_t sequence, uint32_t count, const ScoredBox* boxes) {
        auto& stats = *hardware_->stats;
        uint32_t started = 0;
        auto* buffer = hardware_->framebuffers[next_];
        const auto rendered = buffer::readImage(preview_, IMAGE_FORMAT_RGB888,
            [&](const buffer::ImageMetadata& meta, const std::byte* pixels) {
                if (sequence != stats.frames_presented + 1 || meta.sequence != sequence) {
                    ++stats.ownership_errors;
                    return static_cast<cg_status>(-821);
                }
                started = meta.started;
                face_render(buffer, reinterpret_cast<const uint8_t*>(pixels), boxes, count);
                return CG_SUCCESS;
            });
        if (rendered != CG_SUCCESS) return rendered;
        ++stats.nms;
        stats.last_detections = count;
        stats.detections += count;
        const uint32_t work = osKernelGetSysTimerCount() - started;
        if (work > stats.processing_ticks_max) stats.processing_ticks_max = work;
        const int error = lcd_present(buffer);
        if (error) return static_cast<cg_status>(error);
        next_ ^= 1U;
        ++stats.frames_presented;
        const uint32_t elapsed = osKernelGetSysTimerCount() - started;
        const uint32_t period = (uint64_t(osKernelGetSysTimerFreq()) * periodMs_) / 1000;
        stats.last_frame_ticks = elapsed;
        if (elapsed > stats.frame_ticks_max) stats.frame_ticks_max = elapsed;
        if (elapsed > period) ++stats.frame_deadline_misses;
        else {
            const uint32_t delay = uint64_t(period - elapsed) * osKernelGetTickFreq() / osKernelGetSysTimerFreq();
            if (delay) osDelay(delay);
        }
        return CG_SUCCESS;
    }

    buffer::Output nextFrame_;
    HardwareParams *hardware_;
    uint32_t periodMs_;
    unsigned next_ = 1;
    BufferPtr preview_;
};
#endif
#endif
