// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "DetectionEvent.hpp"
#include "board_nodes.h"
#include "retinaface_image.h"

class Display : public StreamNode, public ContextSwitch {
public:
    Display(EventQueue* queue, const DisplayParams& params)
        : nextFrame_(queue), hardware_(params.hw_) {}

    void subscribe(int, StreamNode& dst, int port) final { nextFrame_.subscribe(dst, port); }
    int pause() final { preview_.reset(); return CG_SUCCESS; }
    int resume() final { return CG_SUCCESS; }

    cg_status processEvent(int port, Event&& event) final {
        if (port == 0) {
            return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB565,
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
        const auto status = buffer::readImage(frame, IMAGE_FORMAT_RGB565, [](const buffer::ImageMetadata& meta, const std::byte*) {
            return meta.width == RETINAFACE_EDGE && meta.height == RETINAFACE_EDGE &&
                meta.stride == RETINAFACE_EDGE * 2 ? CG_SUCCESS : CG_BUFFER_ERROR;
        });
        if (status == CG_SUCCESS) preview_ = std::move(frame);
        return status;
    }

    cg_status present(uint32_t sequence, uint32_t count, const ScoredBox* boxes) {
        auto& back = *hardware_->back_buffer;
        auto* framebuffer = hardware_->framebuffers[back];
        uint32_t started = 0;
        const auto rendered = buffer::readImage(preview_, IMAGE_FORMAT_RGB565,
            [&](const buffer::ImageMetadata& meta, const std::byte* pixels) {
                if (sequence != meta.sequence || count > RETINAFACE_MAX_BOXES) return CG_BUFFER_ERROR;
                started = meta.started;
                retinaface_render(framebuffer, reinterpret_cast<const uint16_t*>(pixels), boxes, count,
                                  hardware_->preview_edge);
                return CG_SUCCESS;
            });
        if (rendered != CG_SUCCESS) return rendered;
        const unsigned edge = hardware_->preview_edge;
        const unsigned native_x = (RETINAFACE_LCD_HEIGHT - edge) / 2;
        const unsigned native_y = (RETINAFACE_LCD_WIDTH - edge) / 2;
        int error = lcd_submit_region(framebuffer, native_x, native_y, edge, edge);
        if (!error) error = lcd_wait_for_release();
        if (error) return static_cast<cg_status>(error);
        back ^= 1U;
        auto& stats = *hardware_->stats;
        const uint32_t elapsed = osKernelGetSysTimerCount() - started;
        stats.last_present_tick = osKernelGetTickCount();
        if (elapsed > stats.max_frame_ticks) stats.max_frame_ticks = elapsed;
        if (elapsed > stats.timer_hz / 10) ++stats.over_budget;
        stats.last_faces = count;
        if (count > stats.max_faces) stats.max_faces = count;
        ++stats.presented;
        return CG_SUCCESS;
    }

    buffer::Output nextFrame_;
    HardwareParams *hardware_;
    BufferPtr preview_;
};
