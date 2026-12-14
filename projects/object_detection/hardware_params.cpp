// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"
#include "detection_image_config.hpp"
#include "../../common/nodes_impl/c/CameraCaptureSession.hpp"
#include "board_nodes.h"
#include <cstring>
namespace {
alignas(32) std::byte camera_buffer[CameraCaptureSession::storageBytes(BOARD_CAMERA_BYTES)]
    __attribute__((section(".bss.camera_frame_buf")));
alignas(32) uint16_t framebuffers[2][LCD_PIXELS] __attribute__((section(".bss.lcd_frame_buf")));
CameraCaptureSession camera;
stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) + 192 * 192 * 3> rgbStorage
    __attribute__((section(".bss.ai_pool")));
stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) + 192 * 192> grayStorage
    __attribute__((section(".bss.ai_pool")));
stream_buffer::PoolStorage<1, 648 + 2592> headStorage;
stream_buffer::PoolStorage<3, 540 * sizeof(ScoredBox)> boxStorage;
}

extern "C" {
StreamStats stream_stats;
int hardware_params_init(HardwareParams *params)
{
    if (!params) return -800;
    extern void *detection_module(void);
    *params = {};
    params->module = detection_module();
    params->camera = &camera; params->stats = &stream_stats;
    params->framebuffers[0] = framebuffers[0]; params->framebuffers[1] = framebuffers[1];
    std::memset(framebuffers, 0, sizeof(framebuffers));
    // Touch and camera share I2C1; this demo does not use touch. Initializing
    // GT911 would retain its callback and prevent the sensor's completion flag.
    int error = lcd_init_display(framebuffers[0]);
    if (!error) {
        appParams.crop.pool = rgbStorage.init("Detector RGB888");
        appParams.gray.pool = grayStorage.init("Detector grayscale");
        appParams.network.pool = headStorage.init("Detector outputs");
        // Decode and NMS share the same box pool across their event handoff.
        appParams.decode.pool = boxStorage.init("Detector boxes");
        appParams.nms.pool = appParams.decode.pool;
        if (!appParams.crop.pool || !appParams.gray.pool || !appParams.network.pool || !appParams.decode.pool)
            error = CG_MEMORY_ALLOCATION_FAILURE;
    }
    if (!error) error = camera.init(camera_buffer, sizeof(camera_buffer), 2 * osKernelGetTickFreq());
    if (error) hardware_params_uninit(params);
    return error;
}
void hardware_params_uninit(HardwareParams *params)
{
    camera.uninit();
    appParams.nms.pool = nullptr;
    for (auto* pool : {&appParams.crop.pool, &appParams.gray.pool, &appParams.network.pool, &appParams.decode.pool}) {
        if (*pool) osMemoryPoolDelete(*pool);
        *pool = nullptr;
    }
    if (params) *params = {};
}
void record_camera_capture_stats(void)
{
    const auto& capture = camera.progress();
    stream_stats.captured = capture.frames;
    stream_stats.frame_started = capture.started;
    stream_stats.capture_timeouts = camera_timeouts;
    stream_stats.camera_errors = camera_errors;
}
}
