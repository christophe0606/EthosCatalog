// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"

/** @brief Rotate a shared RGB565 image 90 degrees clockwise without resampling. */
class Rgb565RotateClockwise : public StreamNode {
public:
    /** @brief Bind the pool that owns the rotated frames. */
    Rgb565RotateClockwise(EventQueue* queue, const Rgb565RotateClockwiseParams& params)
        : output_(queue), pool_(params.pool) {}

    cg_status init() final { return pool_ ? CG_SUCCESS : CG_INIT_FAILURE; }

    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB565,
                              [&](BufferPtr frame) { return rotate(frame); });
    }

private:
    cg_status rotate(const BufferPtr& frame) {
        BufferPtr rotated;
        const auto status = buffer::readImage(frame, IMAGE_FORMAT_RGB565,
            [&](const buffer::ImageMetadata& input, const std::byte* pixels) {
                auto meta = input;
                meta.width = input.height;
                meta.height = input.width;
                meta.stride = meta.width * sizeof(uint16_t);
                rotated = stream_buffer::allocate(pool_, sizeof(meta) + meta.stride * meta.height);
                if (!rotated) return CG_MEMORY_ALLOCATION_FAILURE;

                return buffer::writeBuffer(rotated, [&](std::byte* dest, uint32_t) {
                    const auto* src = reinterpret_cast<const uint16_t*>(pixels);
                    auto* out = reinterpret_cast<uint16_t*>(dest + sizeof(meta));
                    const uint32_t inputStride = input.stride / sizeof(uint16_t);
                    // The bottom-to-top columns of the input become the left-to-right output rows.
                    for (uint32_t y = 0; y < meta.height; ++y) {
                        for (uint32_t x = 0; x < meta.width; ++x) {
                            out[y * meta.width + x] = src[(input.height - 1 - x) * inputStride + y];
                        }
                    }
                    std::memcpy(dest, &meta, sizeof(meta));
                    return CG_SUCCESS;
                });
            });
        return status == CG_SUCCESS ? output_.postImage(IMAGE_FORMAT_RGB565, std::move(rotated)) : status;
    }

    buffer::Output output_;
    const osMemoryPoolId_t pool_;
};
