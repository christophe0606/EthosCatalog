// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <atomic>
#include <cstdint>

struct StreamIterationTiming {
    uint32_t budgetTicks = 0;
    uint32_t maxTicks = 0;
    uint32_t deadlineMisses = 0;
    uint32_t excludedTicks = 0;

    void record(uint32_t elapsedTicks) {
        const uint32_t ticks = elapsedTicks >= excludedTicks ? elapsedTicks - excludedTicks : 0;
        if (ticks > maxTicks) maxTicks = ticks;
        if (ticks > budgetTicks) ++deadlineMisses;
    }
};

struct StreamRunState {
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> finishRequested{false};
    // Written and read on the dataflow thread, reset before releasing it.
    bool endOfInput = false;
    StreamIterationTiming timing;
};
