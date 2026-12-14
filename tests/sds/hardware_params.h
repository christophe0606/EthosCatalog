// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "MicrophoneInput.h"

#ifdef __cplusplus
class SdsSession;
class CameraCaptureSession;
#else
typedef struct SdsSession SdsSession;
typedef struct CameraCaptureSession CameraCaptureSession;
#endif

typedef struct HardwareParams {
    SdsSession* sds;
    CameraCaptureSession* camera;
    MicrophoneInput microphone;
} HardwareParams;
