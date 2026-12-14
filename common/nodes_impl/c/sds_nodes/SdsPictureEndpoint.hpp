// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "SdsEndpoint.hpp"

enum class SdsPictureOverflowPolicy { Fail, Skip };

/** @brief Size one replay pool block, including metadata for typed image
 * events. */
constexpr uint32_t
sdsPicturePoolBlockBytes(uint32_t pictureBytes,
                         ImageFormat format = IMAGE_FORMAT_UNSPECIFIED) {
  return stream_buffer::blockBytes(
      pictureBytes +
      (format == IMAGE_FORMAT_UNSPECIFIED ? 0 : sizeof(buffer::ImageMetadata)));
}
