// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "cmsis_os2.h"
#include "stream_types.h"
#include "tile_grid.hpp"

#include <atomic>

#ifndef SPAN_DEMO_SCALE
#define SPAN_DEMO_SCALE 3
#endif

namespace span {
inline constexpr unsigned demoScale = SPAN_DEMO_SCALE;
static_assert(demoScale == 2 || demoScale == 3);
inline constexpr TileGeometry smallGeometry{demoScale, demoScale == 2 ? 160U : 107U};
inline constexpr TileGeometry largeGeometry{demoScale, demoScale == 2 ? 320U : 213U};
inline constexpr uint32_t frameReady = 1U;
inline constexpr uint32_t replayFinished = 2U;
inline constexpr uint32_t streamError = 4U;
inline constexpr uint32_t playbackEvents = frameReady | replayFinished | streamError;
}

struct SpanLcd {
    uint16_t *frames[2];
    unsigned front = 0;
};

struct SpanPlayback {
    osThreadId_t supervisor;
    std::atomic<bool> cancel{false};
    std::atomic<int32_t> error{0};

    void fail(int32_t status);
};
