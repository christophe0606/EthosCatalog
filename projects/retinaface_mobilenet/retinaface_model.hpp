// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "model/model_memory.h"
#include "nodes_impl/c/DetectionTypes.h"

#include <cstdint>

inline constexpr unsigned RETINAFACE_EDGE = 320;
inline constexpr unsigned RETINAFACE_PIXELS = RETINAFACE_EDGE * RETINAFACE_EDGE;
inline constexpr unsigned RETINAFACE_HEAD_COUNT = 3;
inline constexpr unsigned RETINAFACE_MAX_BOXES = 4200;

#if RETINAFACE_FLOAT_INPUT
using RetinaFacePixel = float;
#else
using RetinaFacePixel = int8_t;
#endif

struct RetinaFaceInput {
  RetinaFacePixel pixels[RETINAFACE_PIXELS * 3];
};

struct RetinaFaceHead {
  const float *logits;
  const float *deltas;
};

struct RetinaFaceModel;
using RetinaFaceClock = uint32_t (*)();

/** Load the embedded PTE and bind its activation arena for this boot. */
int retinaface_load(RetinaFaceModel **model);

/** Expand RGB565 to the selected variant's NHWC BGR input tensor. */
void retinaface_prepare_input(const RetinaFaceModel *model,
                              const uint16_t *pixels, RetinaFaceInput *input);

/** Run forward once. Output views remain valid until the next call. */
int retinaface_forward(RetinaFaceModel *model, RetinaFaceInput *input,
                       RetinaFaceHead *heads, RetinaFaceClock clock = nullptr,
                       uint32_t *invocation_ticks = nullptr);

/** Decode 4,200 priors with 0.6 face confidence and 0.4 IoU NMS.
 * Work and output each hold RETINAFACE_MAX_BOXES entries. Output uses exclusive
 * maxima.
 */
uint32_t retinaface_decode(const RetinaFaceHead *heads, ScoredBox *work,
                           ScoredBox *output);
