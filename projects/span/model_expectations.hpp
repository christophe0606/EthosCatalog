// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "model_pte.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace span {

inline constexpr std::array methodNames{
    "stem", "sptb_0", "sptb_1", "sptb_2", "sptb_3", "sptb_4", "sptb_5", "tail",
};

struct ModelExpectations {
    std::array<uint32_t, methodNames.size()> delegateCalls;
    std::array<float, 3> tailSamples;
    float tailTolerance = 0.001F;

    constexpr uint32_t totalDelegateCalls() const {
        uint32_t total = 0;
        for (const auto calls : delegateCalls) total += calls;
        return total;
    }
};

#ifdef SPAN_MODEL_ARENA_BYTES
inline constexpr std::size_t modelArenaBytes = SPAN_MODEL_ARENA_BYTES;
inline constexpr std::size_t modelTempBytes = SPAN_MODEL_TEMP_BYTES;
inline constexpr ModelExpectations x2Expectations SPAN_MODEL_X2_EXPECTATIONS;
inline constexpr ModelExpectations x3Expectations SPAN_MODEL_X3_EXPECTATIONS;
#else
inline constexpr std::size_t modelArenaBytes = 1056 * 1024;
inline constexpr std::size_t modelTempBytes = 672 * 1024;

inline constexpr ModelExpectations x2Expectations{
    {1, 19, 19, 19, 19, 19, 19, 2}, {-0.005711287F, 0.004627824F, 0.424139202F},
};
inline constexpr ModelExpectations x3Expectations{
    {1, 19, 19, 19, 19, 19, 19, 2}, {0.020823658F, 0.206656143F, 0.483545154F},
};
#endif

}  // namespace span
