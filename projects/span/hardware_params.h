// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct SpanLcd;
struct SpanPlayback;

typedef struct {
    void *module;
    struct SpanLcd *lcd;
    struct SpanPlayback *playback;
    uint32_t input_edge;
} HardwareParams;

int hardware_params_init(HardwareParams *params);
void hardware_params_reset_board(void);

#ifdef __cplusplus
}
#endif
