// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef __cplusplus
namespace arm::embedded {
class EmbeddedModule;
}
using AudioEmbeddedModule = arm::embedded::EmbeddedModule;
class SdsSession;
class StreamRunService;
struct StreamRunState;
#else
typedef struct AudioEmbeddedModule AudioEmbeddedModule;
typedef struct SdsSession SdsSession;
typedef struct StreamRunService StreamRunService;
#endif

/** @brief Resources supplied to the graph for the lifetime of its workers. */
typedef struct {
  SdsSession *sds;
  AudioEmbeddedModule *model;
  StreamRunService *service;
} HardwareParams;

#ifdef __cplusplus
extern "C++" {
/** @brief Load the single MRAM-backed ExecuTorch method and retain its pools.
 */
AudioEmbeddedModule *hardware_load_model();

/** @brief Initialize the MRAM model, display, event pool and USB service. */
int hardware_params_init(HardwareParams &hardware, StreamRunState &run);

/** @brief Release the SDS service and pool after queued events are freed. */
void hardware_params_uninit();
}
#endif
