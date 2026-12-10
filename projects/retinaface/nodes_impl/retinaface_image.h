// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#include "DetectionTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    RETINAFACE_EDGE = 320,
    RETINAFACE_PIXELS = RETINAFACE_EDGE * RETINAFACE_EDGE,
    RETINAFACE_HEAD_COUNT = 3,
    RETINAFACE_MAX_BOXES = 2 * (10 * 10 + 20 * 20 + 40 * 40),
    RETINAFACE_LCD_WIDTH = 800,
    RETINAFACE_LCD_HEIGHT = 480,
};

typedef struct {
    const float *logits;
    const float *deltas;
} RetinaFaceHead;

typedef union RetinaFaceInput {
    float rgb[RETINAFACE_PIXELS * 3];
    int8_t quantized_rgb[RETINAFACE_PIXELS * 3];
} RetinaFaceInput;

/** Rotate and downsample the 640×480 RGB565 sensor view into an upright square.
 * Black columns center the full 240×320 view in the model input.
 */
void retinaface_camera_letterbox(const uint16_t *sensor, uint16_t *square);
void retinaface_rgb_input(const uint16_t *square, float *nhwc_rgb);

// The heads contain raw NHWC tensors at strides 32, 16 and 8.
// Workspace and output each hold RETINAFACE_MAX_BOXES entries.
uint32_t retinaface_decode(const RetinaFaceHead *heads, ScoredBox *workspace, ScoredBox *output);

// The caller clears each framebuffer once. Scale stays fixed per framebuffer.
void retinaface_render(uint16_t *panel, const uint16_t *square, const ScoredBox *boxes,
                       uint32_t count, unsigned preview_edge);

#ifdef __cplusplus
}
#endif
