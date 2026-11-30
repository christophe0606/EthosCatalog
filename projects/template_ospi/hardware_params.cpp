// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"
#include "embedded_runtime.hpp"
#include "board_nodes.h"
#include "app_sizes.h"
#include "model_pte.h"
namespace {
alignas(32) uint8_t method_pool[APP_METHOD_POOL_SIZE] __attribute__((section(APP_POOL_SECTION)));
alignas(32) uint8_t temp_pool[APP_TEMP_POOL_SIZE] __attribute__((section(APP_POOL_SECTION)));
alignas(32) float inference_input[MIC_BLOCK_SAMPLES] __attribute__((section(APP_POOL_SECTION)));
alignas(32) uint16_t framebuffers[2][LCD_PIXELS] __attribute__((section(".bss.lcd_frame_buf")));
bool microphone_start_attempted;
}
extern "C" {
volatile uint32_t model_verified, model_crc32;
}

int hardware_params_init(HardwareParams *params)
{
    if (!params) return -400;
    // app_prepare enabled XIP. Verify the separately programmed PTE in place
    // before constructing the runtime; no model copy is made into SRAM.
    uint32_t crc = 0xffffffffU;
    for (size_t i = 0; i < model_pte_size; ++i) {
        crc ^= model_pte[i];
        for (unsigned b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    model_crc32 = ~crc;
    if (model_pte_size != MODEL_PTE_SIZE_BYTES || model_crc32 != MODEL_PTE_CRC32) return -311;
    model_verified = 1;
    auto* module = arm::embedded::initialize_runtime(model_pte, model_pte_size,
        method_pool, sizeof(method_pool), temp_pool, sizeof(temp_pool));
    if (!module) return -400;
    *params = {};
    params->module = module;
    params->inference_input = inference_input;
    params->inference_samples = sizeof(inference_input)/sizeof(float);
    params->framebuffers[0] = framebuffers[0];
    params->framebuffers[1] = framebuffers[1];
    params->model_size = model_pte_size;
    params->method_pool_size = sizeof(method_pool);
    params->temp_pool_size = sizeof(temp_pool);
    return 0;
}

int hardware_lcd_start(uint16_t *initial_frame)
{
    return lcd_init(initial_frame);
}

int hardware_microphone_start(uint32_t sample_rate, uint32_t block_samples)
{
    microphone_start_attempted = true;
    return microphone_start_configured(sample_rate, block_samples);
}

void hardware_params_uninit(HardwareParams *params)
{
    // The graph threads have exited, so no thread can be reading from the PDM.
    if (microphone_start_attempted) {
        microphone_stop();
        microphone_start_attempted = false;
    }
    // The LCD retains its last frame and ExecuTorch retains its pools until reset.
    if (params) *params = {};
}
