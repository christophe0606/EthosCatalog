// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "network.hpp"
#include <array>
#include <atomic>

namespace zipformer {

enum EventSelector {
    windowSelector, encodedSelector, tokensSelector, completeSelector, predictSelector,
    joinSelector, drainSelector, selectorCount
};

// One feature transaction remains in flight until the decoder's ACK. The
// producer of each payload owns it until the consumer has finished.
struct FeatureWindow {
    std::array<float, encoderFeatureCount> features;
    uint32_t epoch, readyTick;
};

struct EncodedWindow {
    std::array<float, encoderFrames * encoderWidth> frames;
    uint32_t epoch, readyTick, started;
};

struct TokenBatch {
    std::array<uint16_t, encoderFrames> tokens;
    uint32_t count, readyTick;
};

struct DrainSignal {
    static constexpr int pending = 1;
    std::atomic<int> status{pending};
};

}  // namespace zipformer
