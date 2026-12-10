// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "Rgb565CenterCrop.hpp"
#include <stdbool.h>
#include <stddef.h>

static bool valid_images(const uint16_t *src, uint32_t width, uint32_t height, uint32_t stride,
                         uint32_t out_width, uint32_t out_height, const uint8_t *out)
{
    return src && out && width && height && out_width && out_height && stride >= width &&
        (uint64_t)stride * height <= SIZE_MAX / sizeof(uint16_t) &&
        (uint64_t)out_width * out_height <= SIZE_MAX / 3;
}

/** @brief Expand each packed RGB565 channel by repeating its high bits. */
static inline void store_rgb888(uint16_t pixel, uint8_t *out)
{
    const uint32_t red = pixel >> 11;
    const uint32_t green = (pixel >> 5) & 63;
    const uint32_t blue = pixel & 31;
    out[0] = (uint8_t)((red << 3) | (red >> 2));
    out[1] = (uint8_t)((green << 2) | (green >> 4));
    out[2] = (uint8_t)((blue << 3) | (blue >> 2));
}

int rgb565_center_crop(const uint16_t *src, uint32_t width, uint32_t height, uint32_t stride,
                       uint32_t crop_width, uint32_t crop_height, uint8_t *out)
{
    if (!valid_images(src, width, height, stride, crop_width, crop_height, out) ||
        crop_width > width || crop_height > height) return -1;

    const uint32_t left = (width - crop_width) / 2;
    const uint32_t top = (height - crop_height) / 2;
    for (uint32_t y = 0; y < crop_height; ++y) {
        const uint16_t *row = src + (size_t)(top + y) * stride + left;
        for (uint32_t x = 0; x < crop_width; ++x, out += 3) {
            store_rgb888(row[x], out);
        }
    }
    return 0;
}

int rgb565_center_crop_resize(const uint16_t *src, uint32_t width, uint32_t height, uint32_t stride,
                              uint32_t out_width, uint32_t out_height, uint8_t *out)
{
    if (!valid_images(src, width, height, stride, out_width, out_height, out)) return -1;

    const uint64_t scaled_width = (uint64_t)width * out_height;
    const uint64_t scaled_height = (uint64_t)height * out_width;
    const uint32_t crop_width = scaled_width > scaled_height ? (uint32_t)(scaled_height / out_height) : width;
    const uint32_t crop_height = scaled_height > scaled_width ? (uint32_t)(scaled_width / out_width) : height;
    if (!crop_width || !crop_height) return -1;

    const uint32_t left = (width - crop_width) / 2;
    const uint32_t top = (height - crop_height) / 2;
    const uint32_t x_step = crop_width / out_width;
    const uint32_t x_remainder = crop_width % out_width;
    const uint32_t first_x = (crop_width / 2) / out_width;
    const uint32_t first_remainder = (crop_width / 2) % out_width;
    for (uint32_t y = 0; y < out_height; ++y) {
        const uint32_t src_y = (uint32_t)(((uint64_t)y * crop_height + crop_height / 2) / out_height);
        const uint16_t *row = src + (size_t)(top + src_y) * stride + left;
        uint32_t src_x = first_x;
        uint32_t remainder = first_remainder;
        for (uint32_t x = 0; x < out_width; ++x, out += 3) {
            store_rgb888(row[src_x], out);

            // Advance the center sample without dividing for every output pixel.
            src_x += x_step;
            if (remainder >= out_width - x_remainder) {
                ++src_x;
                remainder -= out_width - x_remainder;
            } else {
                remainder += x_remainder;
            }
        }
    }
    return 0;
}
