// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hardware_params.h"
#include "nodes_impl/retinaface_image.h"

int retinaface_load(RetinaFaceModel **model);
void retinaface_prepare_input(const RetinaFaceModel *model, const uint16_t *pixels,
                             RetinaFaceInput *input);
int retinaface_forward(RetinaFaceModel *model, RetinaFaceInput *input, RetinaFaceHead *heads,
                       uint32_t *invocation_ticks = nullptr);
