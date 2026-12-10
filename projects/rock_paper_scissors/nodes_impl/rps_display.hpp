// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

/** @brief Initialize landscape preview scanout with two black buffers. */
int rps_display_init(uint32_t extraMemoryBlocks = 0);

/** @brief Present one frame with its predicted label and confidence. */
int rps_display_frame(const uint8_t* pixels, const uint8_t* result);
