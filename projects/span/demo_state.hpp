// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "cmsis_os2.h"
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

struct SpanDemoStats {
    uint32_t crc32, startup_state, startup_tile_ticks, program_bytes;
    uint32_t timer_hz, input_edge, output_edge, session_ticks;
    uint32_t received_frames, reconstructed_frames, displayed_frames, recorded_frames;
    uint32_t tiles_completed, last_timeslot, last_tile_ticks, processing_start_tick, last_processing_ticks, last_frame_ticks;
    uint32_t delegate_calls, overflow, control_exchanges, dropped_events, io_timeouts;
    uint64_t npu_cycles;
    int32_t model_error, lcd_error, stream_error, transport_error;
};

extern "C" volatile SpanDemoStats spanDemoStats;
