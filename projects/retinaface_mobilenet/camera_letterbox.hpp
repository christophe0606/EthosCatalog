// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

/** Rotate the DevKit-E8 VGA camera image upright and center it on a 320x320
 * RGB565 canvas. */
void retinaface_camera_letterbox(const uint16_t *sensor, uint16_t *square);
