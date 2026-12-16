// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "HeadsEvent.hpp"
#include "app_params.h"

#include <cstring>

/** @brief Run RetinaFace forward once per square image. */
class Inference : public StreamNode {
public:
  Inference(EventQueue *queue, const InferenceParams &params)
      : output_(queue), hardware_(params.hw_), head_pool_(params.headPool) {}

  cg_status init() final {
    return hardware_->model && hardware_->input && hardware_->stats &&
                   head_pool_
               ? CG_SUCCESS
               : CG_INIT_FAILURE;
  }

  void subscribe(int, StreamNode &dst, int port) final {
    output_.subscribe(dst, port);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0)
      return CG_BUFFER_ERROR;
    return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB565,
                                [&](BufferPtr frame) { return infer(frame); });
  }

private:
  cg_status infer(const BufferPtr &frame) {
    uint32_t sequence = 0;
    const auto received = buffer::readImage(
        frame, IMAGE_FORMAT_RGB565,
        [&](const buffer::ImageMetadata &meta, const std::byte *) {
          sequence = meta.sequence;
          return CG_SUCCESS;
        });
    if (received != CG_SUCCESS)
      return received;

    retinaface_event::Heads heads{};
    uint32_t elapsed = 0;
    const auto error =
        retinaface_forward(hardware_->model, hardware_->input, heads.values,
                           osKernelGetSysTimerCount, &elapsed);
    if (error)
      return static_cast<cg_status>(error);
    auto &stats = *hardware_->stats;
    ++stats.inferred;
    if (elapsed > stats.max_inference_ticks)
      stats.max_inference_ticks = elapsed;

    auto descriptors = stream_buffer::allocate(head_pool_, sizeof(heads));
    if (!descriptors)
      return CG_MEMORY_ALLOCATION_FAILURE;
    const auto stored =
        buffer::writeBuffer(descriptors, [&](std::byte *data, uint32_t) {
          std::memcpy(data, &heads, sizeof(heads));
          return CG_SUCCESS;
        });
    return stored == CG_SUCCESS
               ? output_.post(kValue, sequence, std::move(descriptors))
               : stored;
  }

  buffer::Output output_;
  HardwareParams *hardware_;
  osMemoryPoolId_t head_pool_;
};
