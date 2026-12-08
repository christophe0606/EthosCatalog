// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "RTE_Device.h"
#include "app_sizes.h"
#include "board_nodes.h"
#include "cmsis_os2.h"
#include "network.hpp"
#include "se_services_port.h"
#include "transcript.hpp"

#include <cstring>

namespace {
alignas(32) uint16_t framebuffers[2][LCD_PIXELS] __attribute__((section(".bss.lcd_frame_buf")));
#if !defined(STREAM_APP_USES_SDS_SESSION)
zipformer::Microphone microphone;
#endif
static_assert(LCD_PIXELS == zipformer::Transcript::width * zipformer::Transcript::height);
}

#if !defined(STREAM_APP_USES_SDS_SESSION)
namespace zipformer {

int Microphone::read(int16_t *samples, bool &gap) {
    if (!started_) {
        // The interrupt driver binds notification flags to the capture thread.
        const int status = microphone_start_configured(16000, MIC_BLOCK_SAMPLES);
        if (status) {
            microphone_stop();
            return status;
        }
        started_ = true;
    }
    return microphone_read(samples, &gap);
}

void Microphone::stop() {
    if (started_) microphone_stop();
    started_ = false;
}

}  // namespace zipformer
#endif

extern "C" {
volatile ZipformerDemoStats zipformer_demo_stats;

int hardware_params_init(HardwareParams *params) {
    std::memset(framebuffers[0], 0, sizeof(framebuffers[0]));
    const int status = lcd_init_display_window(framebuffers[0], 0, RTE_PANEL_HACTIVE_TIME, SRAM1_MASK);
    if (status) return status;
    params->framebuffers[0] = framebuffers[0];
    params->framebuffers[1] = framebuffers[1];
    zipformer_demo_stats.timer_hz = osKernelGetSysTimerFreq();
    zipformer_demo_stats.front_buffer = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(framebuffers[0]));
    if (const int error = zipformer::initializeNetwork()) return error;
#if defined(STREAM_APP_USES_SDS_SESSION)
    return hardware_params_init_sds(*params);
#else
    params->microphone = &microphone;
    return 0;
#endif
}

void hardware_params_uninit(HardwareParams *params) {
#if defined(STREAM_APP_USES_SDS_SESSION)
    hardware_params_uninit_sds(*params);
#else
    if (params->microphone) params->microphone->stop();
#endif
}
}
