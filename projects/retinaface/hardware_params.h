// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#ifdef __cplusplus
class SdsSession;
class StreamRunService;
struct StreamRunState;
struct RetinaFaceModel;
#else
typedef struct SdsSession SdsSession;
typedef struct StreamRunService StreamRunService;
typedef struct StreamRunState StreamRunState;
typedef struct RetinaFaceModel RetinaFaceModel;
#endif

typedef struct {
    uint32_t timer_hz, tick_hz;
    uint32_t captured, inferred, presented;
    uint32_t last_faces, max_faces;
    uint32_t last_timeslot;
    uint32_t first_capture_tick, last_present_tick;
    uint32_t max_frame_ticks, max_inference_ticks;
    uint32_t over_budget, dropped;
    int32_t source_status, pipeline_status;
} RetinaFaceStats;

typedef struct {
    RetinaFaceModel *model;
    uint16_t *source_pixels;
    uint16_t *preview_pixels;
    uint16_t *framebuffers[2];
    unsigned *back_buffer;
    union RetinaFaceInput *input;
    unsigned preview_edge;
    SdsSession *sds;
    StreamRunState *run;
    StreamRunService *service;
    volatile RetinaFaceStats *stats;
} HardwareParams;

#ifdef __cplusplus
extern "C" {
#endif
int hardware_params_init(HardwareParams *hardware);
void hardware_params_uninit(HardwareParams *hardware);
int retinaface_camera_request(void);
int retinaface_camera_take(uint32_t *start_tick, uint32_t *start_count);

#ifdef __cplusplus
}
#endif
