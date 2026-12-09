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
#endif

extern "C" {
volatile RetinaFaceStats retinaface_stats;
}

namespace {
constexpr unsigned preview_edge = 320;
StreamRunState run;
unsigned back_buffer = 1;
alignas(32) uint16_t framebuffers[2][LCD_PIXELS] __attribute__((section(".bss.retinaface_app")));
alignas(32) float input[RETINAFACE_PIXELS * 3] __attribute__((section(".bss.retinaface_app")));
#ifdef RETINAFACE_SDS
alignas(32) uint16_t source[RETINAFACE_PIXELS] __attribute__((section(".bss.ai_pool")));
#else
static_assert(BOARD_CAMERA_WIDTH == 640 && BOARD_CAMERA_HEIGHT == 480);
alignas(32) uint16_t source[BOARD_CAMERA_BYTES / sizeof(uint16_t)]
    __attribute__((section(".bss.retinaface_app")));
alignas(32) uint16_t preview[RETINAFACE_PIXELS] __attribute__((section(".bss.ai_pool")));
constexpr uint32_t capture_request = 1U;
constexpr uint32_t capture_ready = 2U;
constexpr uint32_t capture_stop = 4U;
osEventFlagsId_t camera_events;
osThreadId_t camera_thread;
uint32_t camera_start_tick, camera_start_count;
int camera_result;

void camera_worker(void*)
{
    for (;;) {
        const auto events = osEventFlagsWait(camera_events, capture_request | capture_stop,
                                             osFlagsWaitAny, osWaitForever);
        if (events & (osFlagsError | capture_stop)) return;
        camera_start_tick = osKernelGetTickCount();
        camera_start_count = osKernelGetSysTimerCount();
        camera_result = camera_capture(source, osKernelGetTickFreq() / 2);
        osEventFlagsSet(camera_events, capture_ready);
    }
}

int start_camera_worker()
{
    const int result = camera_init();
    if (result) return result;
    camera_events = osEventFlagsNew(nullptr);
    if (!camera_events) return -412;
    osThreadAttr_t attributes{};
    attributes.name = "RetinaFace camera";
    attributes.attr_bits = osThreadJoinable;
    attributes.priority = osPriorityAboveNormal;
    attributes.stack_size = 4096;
    camera_thread = osThreadNew(camera_worker, nullptr, &attributes);
    return camera_thread ? 0 : -413;
}
#endif
}

#ifndef RETINAFACE_SDS
extern "C" int retinaface_camera_request(void)
{
    return (osEventFlagsSet(camera_events, capture_request) & osFlagsError) ? -414 : 0;
}

extern "C" int retinaface_camera_take(uint32_t* start_tick, uint32_t* start_count)
{
    if (osEventFlagsWait(camera_events, capture_ready, osFlagsWaitAny, osKernelGetTickFreq()) & osFlagsError) {
        return -415;
    }
    *start_tick = camera_start_tick;
    *start_count = camera_start_count;
    return camera_result;
}
#endif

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
    hardware->input = input;
    hardware->preview_edge = preview_edge;
    hardware->run = &run;
    hardware->stats = &retinaface_stats;
    retinaface_stats.timer_hz = osKernelGetSysTimerFreq();
    retinaface_stats.tick_hz = osKernelGetTickFreq();
#ifdef RETINAFACE_SDS
    hardware->source_pixels = source;
    return retinaface_sds_init(*hardware);
#else
    hardware->source_pixels = source;
    hardware->preview_pixels = preview;
    return start_camera_worker();
#endif
}

extern "C" void hardware_params_uninit(HardwareParams* hardware)
{
#ifdef RETINAFACE_SDS
    retinaface_sds_uninit(*hardware);
#else
    if (camera_thread) {
        osEventFlagsSet(camera_events, capture_stop);
        osThreadJoin(camera_thread);
    }
    if (camera_events) osEventFlagsDelete(camera_events);
#endif
    *hardware = {};
}
