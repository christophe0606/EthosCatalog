// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "SpanDisplay.hpp"

#include "board_nodes.h"

namespace {
constexpr unsigned landscapeWidth = 800;
constexpr unsigned landscapeHeight = 480;
static_assert(landscapeWidth * landscapeHeight == LCD_PIXELS);

uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xf8U) << 8) | ((g & 0xfcU) << 3) | (b >> 3));
}

template<class Pixel>
int present(SpanLcd& lcd, unsigned edge, Pixel sample) {
    const unsigned width = std::min(landscapeHeight, edge);
    const unsigned left = (landscapeWidth - width) / 2;
    const unsigned top = (landscapeHeight - width) / 2;
    const unsigned back = 1U - lcd.front;
    auto *frame = lcd.frames[back];
    std::fill_n(frame, LCD_PIXELS, 0);
    // The panel stores landscape columns, each beginning with its bottom pixel.
    for (unsigned x = 0; x < width; ++x) {
        auto *column = frame + (left + x) * landscapeHeight;
        for (unsigned y = 0; y < width; ++y)
            column[landscapeHeight - 1U - top - y] = sample(y * edge / width, x * edge / width);
    }
    const int status = lcd_present(frame);
    if (!status) lcd.front = back;
    return status;
}
}

cg_status SpanDisplay::init() {
    return hardware_->lcd && hardware_->playback &&
        span::TileGeometry{span::demoScale, hardware_->input_edge}.valid() ? CG_SUCCESS : CG_INIT_FAILURE;
}

int SpanDisplay::startup(SpanLcd& lcd, const float *planar) {
    constexpr unsigned edge = span::inputTileEdge * span::demoScale;
    constexpr size_t channel = edge * edge;
    return present(lcd, edge, [&](unsigned y, unsigned x) {
        const size_t i = y * edge + x;
        const auto byte = [](float value) {
            return static_cast<uint8_t>(255.0F * std::clamp(value, 0.0F, 1.0F) + 0.5F);
        };
        return rgb565(byte(planar[i]), byte(planar[channel + i]), byte(planar[2 * channel + i]));
    });
}

cg_status SpanDisplay::processEvent(int port, Event&& event) {
    if (port != 0 || event.event_id != selectors[picture] || !event.wellFormed<uint32_t, BufferPtr>())
        return CG_BUFFER_ERROR;
    return event.apply<uint32_t, BufferPtr>(&SpanDisplay::display, *this);
}

cg_status SpanDisplay::display(uint32_t timeslot, BufferPtr pixels) {
    if (hardware_->playback->cancel.load()) return CG_SUCCESS;
    const unsigned edge = hardware_->input_edge * span::demoScale;
    if (!pixels) return CG_BUFFER_ERROR;
    bool lockError = false;
    const int status = pixels.lock_shared(lockError, [&](const RawBuffer& buffer) {
        if (buffer.buf_size != 3U * edge * edge || !buffer.buffer()) return -1;
        const auto *rgb = reinterpret_cast<const uint8_t *>(buffer.buffer());
        return present(*hardware_->lcd, edge, [&](unsigned y, unsigned x) {
            const auto *pixel = rgb + 3U * (y * edge + x);
            return rgb565(pixel[0], pixel[1], pixel[2]);
        });
    });
    if (status || lockError) {
        spanDemoStats.lcd_error = lockError ? CG_OS_ERROR : status;
        return CG_BUFFER_ERROR;
    }
    ++spanDemoStats.displayed_frames;
    spanDemoStats.last_timeslot = timeslot;
    osThreadFlagsSet(hardware_->playback->supervisor, span::frameReady);
    return CG_SUCCESS;
}
