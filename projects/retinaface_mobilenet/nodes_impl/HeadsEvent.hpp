// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "retinaface_model.hpp"

namespace retinaface_event {

/**
 * The queue owns a pooled copy of these descriptors. The ExecuTorch method
 * owns the tensor data, and Display gates the next forward until decoding
 * and presentation have finished with the current frame.
 */
struct Heads {
  RetinaFaceHead values[RETINAFACE_HEAD_COUNT];
};

} // namespace retinaface_event
