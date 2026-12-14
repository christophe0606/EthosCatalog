// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/** @brief Convert a centered rectangle to packed RGB888. The source stride is in pixels. */
int rgb565_center_crop(const uint16_t *src, uint32_t width, uint32_t height, uint32_t stride,
                       uint32_t crop_width, uint32_t crop_height, uint8_t *out);

/** @brief Resize the largest centered crop matching the output aspect ratio to packed RGB888. */
int rgb565_center_crop_resize(const uint16_t *src, uint32_t width, uint32_t height, uint32_t stride,
                              uint32_t out_width, uint32_t out_height, uint8_t *out);
#ifdef __cplusplus
}
#ifndef CMSIS_STREAM_C_ONLY
#include "BufferEvent.hpp"
class Rgb565CenterCrop : public StreamNode {
public:
    /** @brief Bind the output pool, crop dimensions, and resize mode. */
    Rgb565CenterCrop(EventQueue* queue, const Rgb565CenterCropParams& params)
        : output_(queue), pool_(params.pool), width_(params.width), height_(params.height),
          resize_(params.resize != 0) {}

    cg_status init() final {
        return pool_ && width_ > 0 && height_ > 0 && uint64_t(width_) * height_ * 3 <= INT32_MAX
            ? CG_SUCCESS : CG_INIT_FAILURE;
    }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB565,
                              [&](BufferPtr input) { return crop(input); });
    }

private:
    cg_status crop(const BufferPtr& input) {
        auto result = stream_buffer::allocate(pool_, sizeof(buffer::ImageMetadata) + uint32_t(width_) * height_ * 3);
        if (!result) return CG_MEMORY_ALLOCATION_FAILURE;
        const auto status = buffer::readImage(input, IMAGE_FORMAT_RGB565, [&](buffer::ImageMetadata meta, const std::byte* pixels) {
            return buffer::writeBuffer(result, [&](std::byte* storage, uint32_t) {
                const auto convert = resize_ ? rgb565_center_crop_resize : rgb565_center_crop;
                const auto error = convert(reinterpret_cast<const uint16_t*>(pixels),
                    meta.width, meta.height, meta.stride / 2, width_, height_,
                    reinterpret_cast<uint8_t*>(storage + sizeof(meta)));
                if (error) return CG_BUFFER_ERROR;
                meta.width = width_;
                meta.height = height_;
                meta.stride = width_ * 3;
                std::memcpy(storage, &meta, sizeof(meta));
                return CG_SUCCESS;
            });
        });
        return status == CG_SUCCESS ? output_.postImage(IMAGE_FORMAT_RGB888, std::move(result)) : status;
    }

    buffer::Output output_;
    osMemoryPoolId_t pool_;
    int32_t width_, height_;
    bool resize_;
};
#endif
#endif
