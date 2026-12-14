// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "rps_display.hpp"
#include "rps_model.hpp"

/** @brief Render a live or replayed frame and its classification on the
 * landscape LCD. */
class RpsDisplay : public StreamNode, public ContextSwitch {
public:
  enum Selector { picture };
  static std::array<uint16_t, 1> selectors;

  explicit RpsDisplay(EventQueue *queue) : nextFrame_(queue) {}

  void subscribe(int, StreamNode &dst, int dstPort) final {
    nextFrame_.subscribe(dst, dstPort);
  }

  int pause() final {
    frame_.reset();
    return CG_SUCCESS;
  }

  int resume() final { return CG_SUCCESS; }

  cg_status processEvent(int port, Event &&event) final {
    if (port == 0) {
      return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB888,
                            [&](BufferPtr frame) {
                              if (frame_ || !frame)
                                return CG_BUFFER_ERROR;
                              frame_ = std::move(frame);
                              return CG_SUCCESS;
                            });
    }
    if (port != 1 || event.event_id != selectors[picture] ||
        !event.wellFormed<uint32_t, BufferPtr>())
      return CG_BUFFER_ERROR;
    const auto status =
        event.apply<uint32_t, BufferPtr>(&RpsDisplay::present, *this);
    frame_.reset();
    return status == CG_SUCCESS ? nextFrame_.post(kDo) : status;
  }

private:
  cg_status present(uint32_t timeslot, BufferPtr payload) {
    // Release the result lock before reading the shared image buffer.
    uint8_t result[RPS_RESULT_BYTES];
    const auto status =
        buffer::readBuffer(payload, [&](const std::byte *data, uint32_t bytes) {
          if (bytes != sizeof(result))
            return CG_BUFFER_ERROR;
          std::memcpy(result, data, bytes);
          return CG_SUCCESS;
        });
    if (status != CG_SUCCESS)
      return status;
    return buffer::readImage(
        frame_, IMAGE_FORMAT_RGB888,
        [&](const buffer::ImageMetadata &meta, const std::byte *pixels) {
          if (meta.timeslot != timeslot || meta.width != RPS_IMAGE_EDGE ||
              meta.height != RPS_IMAGE_EDGE ||
              meta.stride != RPS_IMAGE_EDGE * 3)
            return CG_BUFFER_ERROR;
          return static_cast<cg_status>(rps_display_frame(
              reinterpret_cast<const uint8_t *>(pixels), result));
        });
  }

  buffer::Output nextFrame_;
  BufferPtr frame_;
};
