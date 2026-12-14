// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// BT.601 float32 luma, left-associated, truncated to uint8 then offset -128.
int rgb888_to_gray_int8(const uint8_t *src,uint32_t width,uint32_t height,uint32_t stride,int8_t *out);
#ifdef __cplusplus
}
#ifndef CMSIS_STREAM_C_ONLY
#include "BufferEvent.hpp"
class Rgb888ToGrayInt8 : public StreamNode {
public:
    /** @brief Bind the pool that owns the converted frames. */
    Rgb888ToGrayInt8(EventQueue* queue, const Rgb888ToGrayInt8Params& params)
        : output_(queue), pool_(params.pool) {}

    cg_status init() final { return pool_ ? CG_SUCCESS : CG_INIT_FAILURE; }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB888,
                              [&](BufferPtr input) { return convert(input); });
    }

private:
    cg_status convert(const BufferPtr& input) {
        BufferPtr result;
        const auto status = buffer::readImage(input, IMAGE_FORMAT_RGB888, [&](buffer::ImageMetadata meta, const std::byte* pixels) {
            result = stream_buffer::allocate(pool_, sizeof(meta) + meta.width * meta.height);
            if (!result) return CG_MEMORY_ALLOCATION_FAILURE;
            return buffer::writeBuffer(result, [&](std::byte* storage, uint32_t) {
                const auto error = rgb888_to_gray_int8(reinterpret_cast<const uint8_t*>(pixels),
                    meta.width, meta.height, meta.stride, reinterpret_cast<int8_t*>(storage + sizeof(meta)));
                if (error) return CG_BUFFER_ERROR;
                meta.stride = meta.width;
                std::memcpy(storage, &meta, sizeof(meta));
                return CG_SUCCESS;
            });
        });
        return status == CG_SUCCESS ? output_.postImage(IMAGE_FORMAT_GRAY_INT8, std::move(result)) : status;
    }

    buffer::Output output_;
    osMemoryPoolId_t pool_;
};
#endif
#endif
