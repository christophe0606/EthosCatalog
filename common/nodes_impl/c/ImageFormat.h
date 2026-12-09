// SPDX-License-Identifier: Apache-2.0
#pragma once

// Stable uint32_t format IDs carried as the first argument of an image event.
enum ImageFormat {
    IMAGE_FORMAT_UNSPECIFIED = 0,
    IMAGE_FORMAT_RGB565 = 1,
    IMAGE_FORMAT_RGB888 = 2,
    IMAGE_FORMAT_GRAY_INT8 = 3,
};
