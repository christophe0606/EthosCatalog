// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#ifdef __cplusplus
class CameraCaptureSession;
class SdsSession;
class StreamRunService;
struct StreamRunState;
struct RetinaFaceModel;
#else
typedef struct CameraCaptureSession CameraCaptureSession;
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
  CameraCaptureSession *camera;
  uint16_t *framebuffers[2];
  struct RetinaFaceInput *input;
  SdsSession *sds;
  StreamRunState *run;
  StreamRunService *service;
  volatile RetinaFaceStats *stats;
} HardwareParams;

#ifdef __cplusplus
extern "C" {
#endif
/** Initialize the demo peripherals, inference runtime, and node pools. */
int hardware_params_init(HardwareParams *hardware);
/** Release the capture and graph resources once the workers stop. */
void hardware_params_uninit(HardwareParams *hardware);

#ifdef __cplusplus
}
#endif
