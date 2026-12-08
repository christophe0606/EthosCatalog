// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

typedef struct {
    uint32_t timer_hz;
    uint32_t captures, capture_gaps, frontend_max_ticks;
    uint32_t windows, dropped_windows, pending_peak, submitted;
    uint64_t processing_ticks;
    uint32_t completed, processing_max_ticks, processing_deadline_misses;
    uint32_t latency_max_ticks, total_tokens, last_token;
    uint32_t predictor_requests, predictor_cache_hits;
    uint32_t displayed, scrolls, lines, front_buffer, display_latency_max_ticks;
    int32_t display_error;
    uint32_t pcm_signature, token_signature, epoch;
    float first_features[8];
} ZipformerDemoStats;

typedef struct {
    uint32_t sequence, last_timeslot_ms, records, windows, completed, dropped_windows;
    uint32_t tokens, lcd_frames, lcd_scrolls, pending_peak, processing_deadline_misses;
    uint32_t predictor_requests, predictor_cache_hits;
    uint64_t processing_ticks;
    uint32_t processing_max_ticks, latency_max_ticks, display_latency_max_ticks;
    int32_t result, close_result;
    uint32_t pcm_signature, token_signature, epoch;
    float first_features[8];
} ZipformerSdsReport;

#ifdef __cplusplus
extern "C" {
#endif
extern volatile ZipformerDemoStats zipformer_demo_stats;
extern volatile ZipformerSdsReport zipformer_sds_reports[4];
extern volatile int32_t pipeline_error;
#ifdef __cplusplus
}
#endif
