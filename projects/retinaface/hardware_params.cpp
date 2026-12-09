// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "StreamRunState.hpp"
#include "board_nodes.h"
#include "cmsis_os2.h"
#include "retinaface_model.hpp"
#include "se_services_port.h"

#include <cstring>

#ifdef RETINAFACE_SDS
int retinaface_sds_init(HardwareParams& hardware);
void retinaface_sds_uninit(HardwareParams& hardware);
#else
#include "CameraCaptureSession.hpp"
#endif

extern "C" {
volatile RetinaFaceStats retinaface_stats;
}

namespace {
constexpr unsigned preview_edge = 320;
StreamRunState run;
unsigned back_buffer = 1;
alignas(32) uint16_t framebuffers[2][LCD_PIXELS] __attribute__((section(".bss.retinaface_app")));
alignas(32) RetinaFaceInput input __attribute__((section(".bss.retinaface_app")));
#ifndef RETINAFACE_SDS
static_assert(BOARD_CAMERA_WIDTH == 640 && BOARD_CAMERA_HEIGHT == 480);
alignas(32) uint16_t camera_buffer[BOARD_CAMERA_BYTES / sizeof(uint16_t)]
    __attribute__((section(".bss.retinaface_app")));
alignas(32) uint16_t preview[RETINAFACE_PIXELS] __attribute__((section(".bss.ai_pool")));
CameraCaptureSession camera;
#endif
}

extern "C" int hardware_params_init(HardwareParams* hardware)
{
    int result = retinaface_load(&hardware->model);
    if (result) return result;
    std::memset(framebuffers, 0, sizeof(framebuffers));
    // Later swaps clean only the preview rectangle. Publish the second
    // buffer's black margins to scanout DMA before its first use.
    SCB_CleanDCache_by_Addr(reinterpret_cast<uint32_t*>(framebuffers[1]), sizeof(framebuffers[1]));
    __DSB();
    // The display driver reapplies the run profile. Keep the SRAM1 aperture
    // powered for scanout, model inputs and the ExecuTorch planned arena.
    result = lcd_init_display_window(framebuffers[0], 0, RETINAFACE_LCD_HEIGHT, SRAM1_MASK);
    if (result) return result;
    hardware->framebuffers[0] = framebuffers[0];
    hardware->framebuffers[1] = framebuffers[1];
    hardware->back_buffer = &back_buffer;
    hardware->input = &input;
    hardware->preview_edge = preview_edge;
    hardware->run = &run;
    hardware->stats = &retinaface_stats;
    retinaface_stats.timer_hz = osKernelGetSysTimerFreq();
    retinaface_stats.tick_hz = osKernelGetTickFreq();
#ifdef RETINAFACE_SDS
    return retinaface_sds_init(*hardware);
#else
    hardware->camera = &camera;
    hardware->preview_pixels = preview;
    const uint32_t tick_hz = osKernelGetTickFreq();
    return camera.init(camera_buffer, tick_hz / 2, tick_hz);
#endif
}

extern "C" void hardware_params_uninit(HardwareParams* hardware)
{
#ifdef RETINAFACE_SDS
    retinaface_sds_uninit(*hardware);
#else
    retinaface_stats.source_status = camera.progress().status;
    camera.uninit();
#endif
    *hardware = {};
}
