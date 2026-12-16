// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "app_params.h"
#include "board_nodes.h"
#include "camera_letterbox.hpp"
#include "retinaface_model.hpp"

#include <cstring>

/** @brief Prepare the model tensor and publish its matching square image. */
class Preprocess : public StreamNode {
public:
  Preprocess(EventQueue *queue, const PreprocessParams &params)
      : output_(queue), model_(params.hw_->model), input_(params.hw_->input),
        stats_(params.hw_->stats), pool_(params.pool),
        replay_(params.replay != 0) {}

  cg_status init() final {
    return model_ && input_ && stats_ && (replay_ || pool_) ? CG_SUCCESS
                                                            : CG_INIT_FAILURE;
  }

  void subscribe(int, StreamNode &dst, int port) final {
    output_.subscribe(dst, port);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0)
      return CG_BUFFER_ERROR;
    return buffer::receiveImage(
        std::move(event), IMAGE_FORMAT_RGB565,
        [&](BufferPtr frame) { return prepare(std::move(frame)); });
  }

private:
  cg_status prepare(BufferPtr frame) {
    BufferPtr square;
    if (replay_) {
      square = std::move(frame);
    } else {
      const auto status = buffer::readImage(
          frame, IMAGE_FORMAT_RGB565,
          [&](buffer::ImageMetadata meta, const std::byte *pixels) {
            return letterbox(meta, pixels, square);
          });
      if (status != CG_SUCCESS)
        return status;
      // Return the original DMA buffer before inference uses the square.
      frame.reset();
    }
    const auto prepared = buffer::readImage(
        square, IMAGE_FORMAT_RGB565,
        [&](const buffer::ImageMetadata &meta, const std::byte *pixels) {
          if (meta.width != RETINAFACE_EDGE || meta.height != RETINAFACE_EDGE ||
              meta.stride != RETINAFACE_EDGE * sizeof(uint16_t))
            return CG_BUFFER_ERROR;
          // Display acknowledges each frame before another capture can
          // overwrite the model input shared with Inference.
          retinaface_prepare_input(
              model_, reinterpret_cast<const uint16_t *>(pixels), input_);
          recordCapture(meta);
          return CG_SUCCESS;
        });
    return prepared == CG_SUCCESS
               ? output_.postImage(IMAGE_FORMAT_RGB565, std::move(square))
               : prepared;
  }

  cg_status letterbox(buffer::ImageMetadata meta, const std::byte *pixels,
                      BufferPtr &square) {
    if (meta.width != BOARD_CAMERA_WIDTH ||
        meta.height != BOARD_CAMERA_HEIGHT ||
        meta.stride != BOARD_CAMERA_WIDTH * sizeof(uint16_t))
      return CG_BUFFER_ERROR;
    square = stream_buffer::allocate(
        pool_, sizeof(meta) + RETINAFACE_PIXELS * sizeof(uint16_t));
    if (!square)
      return CG_MEMORY_ALLOCATION_FAILURE;
    return buffer::writeBuffer(square, [&](std::byte *destination, uint32_t) {
      retinaface_camera_letterbox(
          reinterpret_cast<const uint16_t *>(pixels),
          reinterpret_cast<uint16_t *>(destination + sizeof(meta)));
      meta.width = meta.height = RETINAFACE_EDGE;
      meta.stride = RETINAFACE_EDGE * sizeof(uint16_t);
      std::memcpy(destination, &meta, sizeof(meta));
      return CG_SUCCESS;
    });
  }

  void recordCapture(const buffer::ImageMetadata &meta) {
    if (!stats_->captured)
      stats_->first_capture_tick = meta.captureTick;
    stats_->last_timeslot = meta.timeslot;
    stats_->source_status = replay_ ? RETINAFACE_PIXELS * sizeof(uint16_t) : 0;
    ++stats_->captured;
  }

  buffer::Output output_;
  const RetinaFaceModel *model_;
  RetinaFaceInput *input_;
  volatile RetinaFaceStats *stats_;
  osMemoryPoolId_t pool_;
  bool replay_;
};
