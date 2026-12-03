// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

typedef struct SpanDemoStats {
    uint32_t crc32, startup_state, startup_tile_ticks, program_bytes;
    uint32_t timer_hz, input_edge, output_edge, session_ticks;
    uint32_t received_frames, reconstructed_frames, displayed_frames, recorded_frames;
    uint32_t tiles_completed, last_timeslot, last_tile_ticks, processing_start_tick, last_processing_ticks, last_frame_ticks;
    uint32_t delegate_calls, overflow, control_exchanges, dropped_events, io_timeouts;
    uint64_t npu_cycles;
    int32_t model_error, lcd_error, stream_error, transport_error;
} SpanDemoStats;

#ifdef __cplusplus
extern "C" {
#endif
extern volatile SpanDemoStats spanDemoStats;
#ifdef __cplusplus
}
#endif
