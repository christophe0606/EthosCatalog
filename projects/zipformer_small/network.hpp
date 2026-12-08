// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace zipformer {

inline constexpr unsigned encoderFeatureCount = 39 * 80;
inline constexpr unsigned encoderFrames = 8;
inline constexpr unsigned encoderWidth = 256;
inline constexpr unsigned predictorContext = 2;
inline constexpr unsigned predictorWidth = 512;
inline constexpr unsigned vocabulary = 500;

struct MethodTiming {
    uint32_t ticks;
    uint32_t kernelTicks;
};

int initializeNetwork();
void resetEncoder();
int encode(const float *features, float *frames, MethodTiming *timing = nullptr);
int predict(const int32_t *context, float *embedding, MethodTiming *timing = nullptr);
int join(const float *frame, const float *prediction, float *logits, MethodTiming *timing = nullptr);

}  // namespace zipformer
