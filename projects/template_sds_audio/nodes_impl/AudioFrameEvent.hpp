// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "EventQueue.hpp"
#include "NodeSupport.hpp"
#include "StreamBufferPool.hpp"

namespace sds_audio {
inline constexpr int frameSamples = 80;
inline constexpr uint32_t frameBytes = frameSamples * sizeof(int16_t);

/** @brief Decode a timestamped audio frame and transfer its buffer reference.
 */
template <typename Consume>
cg_status receiveFrame(int port, Event &&event, Consume consume) {
  if (port != 0 || event.event_id != kValue ||
      !event.wellFormed<uint32_t, BufferPtr>())
    return CG_BUFFER_ERROR;
  return event.apply<uint32_t, BufferPtr>(std::move(consume));
}

/** @brief Check the payload size under the same lock used by the recorder. */
inline cg_status checkFrame(const BufferPtr &buffer, uint32_t recordBytes) {
  return stream_buffer::read(buffer, [&](const std::byte *, uint32_t size) {
    return size == recordBytes ? CG_SUCCESS : CG_BUFFER_ERROR;
  });
}

/** @brief Queue one frame envelope for the subscribers at normal priority. */
inline cg_status sendFrame(EventOutput &output, uint32_t timeslot,
                           BufferPtr buffer) {
  Event event(kValue, kNormalPriority, timeslot, std::move(buffer));
  if (!event)
    return CG_MEMORY_ALLOCATION_FAILURE;
  return output.sendAsync(std::move(event)) ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
}
} // namespace sds_audio
