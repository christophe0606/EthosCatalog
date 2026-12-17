// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "OcriaPage.hpp"

namespace ocria {

/** Access a landscape RGB565 page under its lock, including padded rows. */
template <typename Read>
cg_status readPage(const BufferPtr &picture, Read read) {
  return buffer::readImage(
      picture, IMAGE_FORMAT_RGB565,
      [&](const buffer::ImageMetadata &meta, const std::byte *pixels) {
        if (meta.width != OCRIA_PAGE_WIDTH || meta.height != OCRIA_PAGE_HEIGHT)
          return CG_BUFFER_ERROR;
        return read(meta, reinterpret_cast<const uint16_t *>(pixels));
      });
}

/** Access the box list under its buffer lock. */
template <typename Read>
cg_status readBoxes(const BufferPtr &payload, Read read) {
  return buffer::readBuffer(
      payload, [&](const std::byte *data, uint32_t size) -> cg_status {
        if (size != sizeof(PageBoxes) ||
            reinterpret_cast<uintptr_t>(data) % alignof(PageBoxes))
          return CG_BUFFER_ERROR;
        const auto &boxes = *reinterpret_cast<const PageBoxes *>(data);
        return boxes.count <= boxes.boxes.size() ? read(boxes)
                                                 : CG_BUFFER_ERROR;
      });
}

} // namespace ocria
