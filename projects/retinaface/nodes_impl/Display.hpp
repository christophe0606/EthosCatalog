// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "board_nodes.h"
#include "retinaface_image.h"

template <typename IN, int count>
class Display : public GenericSink<IN, count> {
public:
    Display(FIFOBase<IN>& input, const DisplayParams& params)
        : GenericSink<IN, count>(input), hardware_(params.hw_) {
        static_assert(count == 1);
    }

    int run() final {
        const auto detection = *this->getReadBuffer();
        auto& back = *hardware_.back_buffer;
        auto* framebuffer = hardware_.framebuffers[back];
        retinaface_render(framebuffer, detection.frame.pixels, detection.boxes, detection.count,
                          hardware_.preview_edge);
        const unsigned edge = hardware_.preview_edge;
        const unsigned native_x = (RETINAFACE_LCD_HEIGHT - edge) / 2;
        const unsigned native_y = (RETINAFACE_LCD_WIDTH - edge) / 2;
        int result = lcd_submit_region(framebuffer, native_x, native_y, edge, edge);
        if (!result) result = lcd_wait_for_release();
        if (result) return result;
        back ^= 1U;
        auto& stats = *hardware_.stats;
        const uint32_t elapsed = osKernelGetSysTimerCount() - detection.frame.started;
        stats.last_present_tick = osKernelGetTickCount();
        if (elapsed > stats.max_frame_ticks) stats.max_frame_ticks = elapsed;
        if (elapsed > stats.timer_hz / 10) ++stats.over_budget;
        stats.last_faces = detection.count;
        if (detection.count > stats.max_faces) stats.max_faces = detection.count;
        ++stats.presented;
        return CG_SUCCESS;
    }

private:
    HardwareParams hardware_;
};
