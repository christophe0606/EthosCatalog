// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "RTE_Device.h"
#include "board_nodes.h"
#include "demo_state.hpp"
#include "se_services_port.h"

#include <cstring>

namespace {
alignas(32) uint16_t lcdFrames[2][LCD_PIXELS] __attribute__((section(".bss.lcd_frame_buf")));
SpanLcd lcd{{lcdFrames[0], lcdFrames[1]}};
}

extern "C" int hardware_params_init(HardwareParams *params) {
    std::memset(lcdFrames[0], 0, sizeof(lcdFrames[0]));
    // Keep SRAM1 available when the display driver updates the run profile.
    const int displayStatus = lcd_init_display_window(lcdFrames[0], 0, RTE_PANEL_HACTIVE_TIME, SRAM1_MASK);
    spanDemoStats.lcd_error = displayStatus;
    if (displayStatus) return displayStatus;
    params->lcd = &lcd;
    return 0;
}

extern "C" void hardware_params_reset_board(void) {
    NVIC_SystemReset();
}
