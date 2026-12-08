// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__ARM_FEATURE_MVE) && (__ARM_FEATURE_MVE & 2)
#include <arm_mve.h>
#endif

namespace zipformer {

template <size_t count>
size_t bestToken(const float *scores) {
    static_assert(count > 0);
#if defined(__ARM_FEATURE_MVE) && (__ARM_FEATURE_MVE & 2)
    // Preserve the first element when it is NaN, like std::max_element.
    // A bit test remains valid when compiled with fast-math.
    uint32_t firstBits;
    std::memcpy(&firstBits, scores, sizeof(firstBits));
    if ((firstBits & 0x7fffffffU) > 0x7f800000U) return 0;

    constexpr size_t vectorEnd = count - count % 4;
    float32x4_t maxima = vdupq_n_f32(scores[0]);
    for (size_t i = 0; i < vectorEnd; i += 4) {
        const float32x4_t candidates = vldrwq_f32(scores + i);
        maxima = vpselq_f32(candidates, maxima, vcmpgtq_f32(candidates, maxima));
    }
    float maximum = vmaxnmvq_f32(scores[0], maxima);
    for (size_t i = vectorEnd; i < count; ++i) {
        if (scores[i] > maximum) maximum = scores[i];
    }

    // Find the earliest equal score across vectors as well as within lanes.
    size_t i = 0;
    for (; i < vectorEnd; i += 4) {
        if (vcmpeqq_n_f32(vldrwq_f32(scores + i), maximum) != 0) break;
    }
    for (; i < count; ++i) {
        if (scores[i] == maximum) return i;
    }
    return 0;
#else
    return static_cast<size_t>(std::max_element(scores, scores + count) - scores);
#endif
}

}  // namespace zipformer
