// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "DetectionEvent.hpp"
#include "app_params.h"
#include "board_nodes.h"
#include "retinaface_model.hpp"

#include <algorithm>
#include <array>

/** @brief Present paired image and box events in the landscape LCD viewport. */
class Display : public StreamNode, public ContextSwitch {
public:
  Display(EventQueue *queue, const DisplayParams &params)
      : next_frame_(queue), hardware_(params.hw_), edge_(params.previewEdge) {}

  cg_status init() final {
    return hardware_->framebuffers[0] && hardware_->framebuffers[1] &&
                   hardware_->stats && edge_ && edge_ <= height_
               ? CG_SUCCESS
               : CG_INIT_FAILURE;
  }

  void subscribe(int, StreamNode &dst, int port) final {
    next_frame_.subscribe(dst, port);
  }

  int pause() final {
    preview_.reset();
    return CG_SUCCESS;
  }

  int resume() final { return CG_SUCCESS; }

  cg_status processEvent(int port, Event &&event) final {
    if (port == 0) {
      return buffer::receiveImage(
          std::move(event), IMAGE_FORMAT_RGB565,
          [&](BufferPtr frame) { return holdPreview(std::move(frame)); });
    }
    if (port != 1)
      return CG_BUFFER_ERROR;
    const auto result = detection::receiveBoxes(
        std::move(event),
        [&](uint32_t sequence, uint32_t count, const ScoredBox *boxes) {
          return present(sequence, count, boxes);
        });
    preview_.reset();
    // The acknowledgement releases the next capture and therefore the
    // next inference that can overwrite the model's output arena.
    return result == CG_SUCCESS ? next_frame_.post(kDo) : result;
  }

private:
  static constexpr unsigned width_ = 800;
  static constexpr unsigned height_ = 480;
  static_assert(width_ * height_ == LCD_PIXELS);

  cg_status holdPreview(BufferPtr frame) {
    if (preview_)
      return CG_BUFFER_ERROR;
    const auto status = buffer::readImage(
        frame, IMAGE_FORMAT_RGB565,
        [](const buffer::ImageMetadata &meta, const std::byte *) {
          return meta.width == RETINAFACE_EDGE &&
                         meta.height == RETINAFACE_EDGE &&
                         meta.stride == RETINAFACE_EDGE * sizeof(uint16_t)
                     ? CG_SUCCESS
                     : CG_BUFFER_ERROR;
        });
    if (status == CG_SUCCESS)
      preview_ = std::move(frame);
    return status;
  }

  cg_status present(uint32_t sequence, uint32_t count, const ScoredBox *boxes) {
    auto *framebuffer = hardware_->framebuffers[back_];
    const unsigned native_x = (height_ - edge_) / 2;
    const unsigned native_y = (width_ - edge_) / 2;
    uint32_t started = 0;
    const auto rendered = buffer::readImage(
        preview_, IMAGE_FORMAT_RGB565,
        [&](const buffer::ImageMetadata &meta, const std::byte *pixels) {
          if (sequence != meta.sequence || count > RETINAFACE_MAX_BOXES)
            return CG_BUFFER_ERROR;
          started = meta.started;
          render(framebuffer, reinterpret_cast<const uint16_t *>(pixels), boxes,
                 count, native_x, native_y);
          return CG_SUCCESS;
        });
    if (rendered != CG_SUCCESS)
      return rendered;
    int error =
        lcd_submit_region(framebuffer, native_x, native_y, edge_, edge_);
    if (!error)
      error = lcd_wait_for_release();
    if (error)
      return static_cast<cg_status>(error);
    back_ ^= 1U;

    auto &stats = *hardware_->stats;
    const uint32_t elapsed = osKernelGetSysTimerCount() - started;
    stats.last_present_tick = osKernelGetTickCount();
    if (elapsed > stats.max_frame_ticks)
      stats.max_frame_ticks = elapsed;
    if (elapsed > stats.timer_hz / 10)
      ++stats.over_budget;
    stats.last_faces = count;
    if (count > stats.max_faces)
      stats.max_faces = count;
    ++stats.presented;
    return CG_SUCCESS;
  }

  unsigned boundary(float coordinate) const {
    const auto pixel = static_cast<unsigned>(
        std::clamp(coordinate, 0.0f, float(RETINAFACE_EDGE)));
    return (pixel * edge_ + RETINAFACE_EDGE - 1) / RETINAFACE_EDGE;
  }

  void render(uint16_t *panel, const uint16_t *square, const ScoredBox *boxes,
              uint32_t count, unsigned native_x, unsigned native_y) const {
    std::array<unsigned, height_> source_rows;
    for (unsigned x = 0; x < edge_; ++x) {
      source_rows[x] =
          ((edge_ - 1 - x) * RETINAFACE_EDGE / edge_) * RETINAFACE_EDGE;
    }
    // The panel's native buffer is portrait. Write one contiguous native row at
    // a time.
    for (unsigned y = 0; y < edge_; ++y) {
      const unsigned source_x = y * RETINAFACE_EDGE / edge_;
      auto *row = panel + (native_y + y) * height_ + native_x;
      for (unsigned x = 0; x < edge_; ++x)
        row[x] = square[source_rows[x] + source_x];
    }

    constexpr uint16_t red = 0xf800;
    for (uint32_t i = 0; i < count; ++i) {
      const auto &box = boxes[i];
      const unsigned x0 = edge_ - boundary(box.y1);
      const unsigned x1 = edge_ - boundary(box.y0);
      const unsigned y0 = boundary(box.x0);
      const unsigned y1 = boundary(box.x1);
      // The network can predict boxes outside the image. Discard
      // empty clipped intervals before converting exclusive maxima.
      if (x0 >= x1 || y0 >= y1)
        continue;
      auto *corner = panel + (native_y + y0) * height_ + native_x + x0;
      const unsigned width = x1 - x0;
      const unsigned height = y1 - y0;
      std::fill_n(corner, width, red);
      std::fill_n(corner + (height - 1) * height_, width, red);
      for (unsigned y = 1; y + 1 < height; ++y) {
        auto *row = corner + y * height_;
        row[0] = row[width - 1] = red;
      }
    }
  }

  buffer::Output next_frame_;
  HardwareParams *hardware_;
  unsigned edge_;
  unsigned back_ = 1;
  BufferPtr preview_;
};
