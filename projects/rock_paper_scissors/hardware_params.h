// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef __cplusplus
class CameraCaptureSession;
class SdsSession;
class StreamRunService;
struct RpsModel;
struct StreamRunState;
#else
typedef struct CameraCaptureSession CameraCaptureSession;
typedef struct SdsSession SdsSession;
typedef struct StreamRunService StreamRunService;
typedef struct RpsModel RpsModel;
#endif

typedef struct {
    CameraCaptureSession* camera;
    SdsSession* sds;
    RpsModel* model;
    StreamRunService* service;
} HardwareParams;

#ifdef __cplusplus
/** @brief Initialize application-owned endpoints for the selected graph. */
int hardware_params_init(HardwareParams& hardware, StreamRunState& run);

/** @brief Release endpoints once the Stream workers have been stopped. */
void hardware_params_uninit();
#endif
