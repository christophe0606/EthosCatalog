// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "nodes_impl/retinaface_image.h"

typedef struct {
    const uint16_t *pixels;
    uint32_t started;
    uint32_t timeslot;
} RetinaFaceFrame;

typedef struct {
    RetinaFaceFrame frame;
    const RetinaFaceHead *heads;
} RetinaFacePrediction;

typedef struct {
    RetinaFaceFrame frame;
    const ScoredBox *boxes;
    uint32_t count;
} RetinaFaceDetection;
