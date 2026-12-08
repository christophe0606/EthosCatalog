// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "stream_types.h"

#ifdef __cplusplus
class SdsSession;
class StreamRunService;
namespace zipformer {
class Microphone {
public:
    int read(int16_t *samples, bool &gap);
    void stop();
private:
    bool started_ = false;
};
}
using ZipformerMicrophone = zipformer::Microphone;
extern "C" {
#else
typedef struct ZipformerMicrophone ZipformerMicrophone;
typedef struct SdsSession SdsSession;
typedef struct StreamRunService StreamRunService;
#endif

typedef struct {
    ZipformerMicrophone *microphone;
    uint16_t *framebuffers[2];
    struct StreamRunState *run;
    SdsSession *sds;
    StreamRunService *streamService;
} HardwareParams;

int hardware_params_init(HardwareParams *params);
void hardware_params_uninit(HardwareParams *params);

#ifdef __cplusplus
}
int hardware_params_init_sds(HardwareParams &params);
void hardware_params_uninit_sds(HardwareParams &params);
#endif
