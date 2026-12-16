// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "HeadsEvent.hpp"
#include "app_params.h"

#include <cstring>

/** @brief Decode the borrowed output heads and publish pool-backed boxes. */
class Postprocess : public StreamNode {
public:
  Postprocess(EventQueue *queue, const PostprocessParams &params)
      : output_(queue), box_pool_(params.pool) {}

  cg_status init() final { return box_pool_ ? CG_SUCCESS : CG_INIT_FAILURE; }

  void subscribe(int, StreamNode &dst, int port) final {
    output_.subscribe(dst, port);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0 || event.event_id != kValue ||
        !event.wellFormed<uint32_t, BufferPtr>())
      return CG_BUFFER_ERROR;
    return event.apply<uint32_t, BufferPtr>(
        [&](uint32_t sequence, BufferPtr descriptors) {
          return decode(sequence, descriptors);
        });
  }

private:
  cg_status decode(uint32_t sequence, const BufferPtr &descriptors) {
    retinaface_event::Heads heads{};
    const auto status = buffer::readBuffer(
        descriptors, [&](const std::byte *data, uint32_t bytes) {
          if (bytes != sizeof(heads))
            return CG_BUFFER_ERROR;
          std::memcpy(&heads, data, sizeof(heads));
          return CG_SUCCESS;
        });
    if (status != CG_SUCCESS)
      return status;

    constexpr uint32_t bytes = RETINAFACE_MAX_BOXES * sizeof(ScoredBox);
    auto work = stream_buffer::allocate(box_pool_, bytes);
    auto boxes = stream_buffer::allocate(box_pool_, bytes);
    if (!work || !boxes)
      return CG_MEMORY_ALLOCATION_FAILURE;
    uint32_t count = 0;
    const auto decoded =
        buffer::writeBuffer(work, [&](std::byte *scratch, uint32_t) {
          return buffer::writeBuffer(boxes, [&](std::byte *output, uint32_t) {
            count = retinaface_decode(heads.values,
                                      reinterpret_cast<ScoredBox *>(scratch),
                                      reinterpret_cast<ScoredBox *>(output));
            return CG_SUCCESS;
          });
        });
    return decoded == CG_SUCCESS
               ? output_.post(kValue, sequence, count, std::move(boxes))
               : decoded;
  }

  buffer::Output output_;
  osMemoryPoolId_t box_pool_;
};
