// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hardware_params.h"
#include "nodes_impl/retinaface_image.h"

int retinaface_load(RetinaFaceModel **model);
int retinaface_forward(RetinaFaceModel *model, float *input, RetinaFaceHead *heads,
                       uint32_t *invocation_ticks = nullptr);
