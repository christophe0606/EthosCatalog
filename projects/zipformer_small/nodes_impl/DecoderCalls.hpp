// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "network.hpp"
#include "LiveEvents.hpp"

namespace zipformer {

// These calls stay within one synchronous event dispatch on the inference
// thread. Method nodes own their outputs until the next call to that method.
struct PredictorCall {
    const int32_t *context;
    const float *embedding = nullptr;
    int status = CG_BUFFER_ERROR;
};

struct JoinerCall {
    const float *frame;
    const float *embedding;
    const float *scores = nullptr;
    int status = CG_BUFFER_ERROR;
};

}  // namespace zipformer
