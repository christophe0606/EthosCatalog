// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "stream_types.h"

#include <stdint.h>

#ifdef __cplusplus
namespace arm::embedded {
class EmbeddedModule;
}
using OcriaEmbeddedModule = arm::embedded::EmbeddedModule;
class SdsSession;
class StreamRunService;
struct StreamRunState;
#else
typedef struct OcriaEmbeddedModule OcriaEmbeddedModule;
typedef struct SdsSession SdsSession;
typedef struct StreamRunService StreamRunService;
typedef struct StreamRunState StreamRunState;
#endif

/** Shared resources with lifetimes spanning all scheduler nodes and patterns.
 */
typedef struct {
  OcriaEmbeddedModule *module;
  float *input;
  uint16_t *framebuffers[2];
  SdsSession *sds;
  StreamRunService *service;
  StreamRunState *run;
  volatile OcriaDemoStats *stats;
} HardwareParams;

#ifdef __cplusplus
/** Verify and load the shared ExecuTorch module during hardware setup. */
bool ocria_demo_model_init(HardwareParams *hardware);

extern "C" {
#endif
/** Initialize the runtime, LCD, and SDS resources before creating nodes. */
int hardware_params_init(HardwareParams *hardware);
/** Release peripheral and pool resources once the scheduler is freed. */
void hardware_params_uninit(HardwareParams *hardware);
#ifdef __cplusplus
}
#endif
