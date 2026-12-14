// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "EventQueue.hpp"
#include "ImageFormat.h"
#include "NodeSupport.hpp"
#include "StreamBufferPool.hpp"

namespace buffer {
/** @brief Header preceding row-major pixels in an image buffer.
 * Stride is in bytes. A one-cache-line header keeps camera DMA separate from
 * the metadata. */
struct ImageMetadata {
  uint32_t width, height, stride, sequence;
  uint32_t
      timeslot; ///< Source-provided timestamp. Camera frames use milliseconds.
  uint32_t started, captureTick, reserved;
};
static_assert(sizeof(ImageMetadata) == 32);

constexpr uint32_t bytesPerPixel(uint32_t format) {
  switch (format) {
  case IMAGE_FORMAT_RGB565:
    return 2;
  case IMAGE_FORMAT_RGB888:
    return 3;
  case IMAGE_FORMAT_GRAY_INT8:
    return 1;
  default:
    return 0;
  }
}

/** @brief Check that the dimensions and stride describe the full pixel payload.
 */
inline bool isValidImage(const ImageMetadata &meta, uint32_t format,
                         uint32_t payloadBytes) {
  const auto bpp = bytesPerPixel(format);
  return bpp && meta.width && meta.height &&
         uint64_t(meta.width) * bpp <= meta.stride &&
         (format != IMAGE_FORMAT_RGB565 || meta.stride % 2 == 0) &&
         uint64_t(meta.stride) * meta.height == payloadBytes;
}

/** @brief Read the entire buffer as bytes under a shared lock. */
template <typename Read>
cg_status readBuffer(const BufferPtr &buffer, Read read) {
  return stream_buffer::read(buffer, read);
}

/** @brief Give the callback writable bytes while the buffer has a single owner.
 */
template <typename Write>
cg_status writeBuffer(BufferPtr &buffer, Write write) {
  if (!buffer)
    return CG_BUFFER_ERROR;
  bool lockError = false;
  const auto status = buffer.lock(lockError, [&](bool shared, RawBuffer &raw) {
    auto *data = raw.buffer();
    return !shared && data ? write(data, raw.buf_size) : CG_BUFFER_ERROR;
  });
  return lockError ? CG_OS_ERROR : status;
}

/** @brief Validate the image layout and pass its metadata and pixels to the
 * callback. */
template <typename Consume>
cg_status readImage(const BufferPtr &buffer, ImageFormat format,
                    Consume consume) {
  return readBuffer(buffer,
                    [&](const std::byte *data, uint32_t size) -> cg_status {
                      ImageMetadata meta{};
                      if (size < sizeof(meta) ||
                          (format == IMAGE_FORMAT_RGB565 &&
                           reinterpret_cast<uintptr_t>(data + sizeof(meta)) %
                               alignof(uint16_t)))
                        return CG_BUFFER_ERROR;
                      std::memcpy(&meta, data, sizeof(meta));
                      if (!isValidImage(meta, format, size - sizeof(meta)))
                        return CG_BUFFER_ERROR;
                      return consume(meta, data + sizeof(meta));
                    });
}

/** @brief Unpack an image event after checking its format tag. */
template <typename Consume>
cg_status receiveImage(Event &&event, ImageFormat expected, Consume consume) {
  if (event.event_id != kValue || !event.wellFormed<uint32_t, BufferPtr>())
    return CG_BUFFER_ERROR;
  return event.apply<uint32_t, BufferPtr>(
      [&](uint32_t format, BufferPtr buffer) -> cg_status {
        return format == static_cast<uint32_t>(expected)
                   ? consume(std::move(buffer))
                   : CG_BUFFER_ERROR;
      });
}

// Queued stage-to-stage delivery. A pause can race with the send while the
// application parks the graph, in which case it may discard this event.
class Output : public EventOutput {
public:
  using EventOutput::EventOutput;

  template <typename... Args>
  cg_status post(uint32_t selector, Args &&...args) {
    if (cg_eventQueue && cg_eventQueue->mustPause())
      return CG_SUCCESS;
    Event event(selector, kNormalPriority, std::forward<Args>(args)...);
    if (!event)
      return CG_MEMORY_ALLOCATION_FAILURE;
    if (sendAsync(std::move(event)) ||
        (cg_eventQueue && cg_eventQueue->mustPause()))
      return CG_SUCCESS;
    return CG_EVENT_QUEUE_FULL;
  }

  /** @brief Queue an image tagged with its pixel format. */
  cg_status postImage(ImageFormat format, BufferPtr buffer) {
    return buffer
               ? post(kValue, static_cast<uint32_t>(format), std::move(buffer))
               : CG_BUFFER_ERROR;
  }
};
} // namespace buffer
