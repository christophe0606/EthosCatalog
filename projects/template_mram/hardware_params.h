// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    void *module;
    float *inference_input;
    size_t inference_samples;
    uint16_t *framebuffers[2];
    size_t model_size, method_pool_size, temp_pool_size;
} HardwareParams;
int hardware_params_init(HardwareParams *params);
void hardware_params_uninit(HardwareParams *params);
int hardware_lcd_start(uint16_t *initial_frame);
// Start from the dataflow thread, which owns the capture notifications.
int hardware_microphone_start(uint32_t sample_rate, uint32_t block_samples);
#ifdef __cplusplus
}
#endif
