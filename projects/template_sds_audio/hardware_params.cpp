// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "StreamBufferPool.hpp"
#include "app_config.hpp"
#include "board_nodes.h"
#include "nodes_impl/PlaybackLCD.hpp"
#include "sds_nodes/SdsRunService.hpp"

namespace {
constexpr uint32_t frameBytes = AUDIO_FRAME_SAMPLES * sizeof(int16_t);
constexpr uint32_t ringBytes = 4096;

alignas(32) uint8_t inputRing[ringBytes], outputRing[ringBytes];
SdsSession::Endpoint playback{"Audio_In", inputRing, sizeof(inputRing)};
SdsSession::Endpoint recorder{"Audio_Out", outputRing, sizeof(outputRing)};
SdsRunService service(&playback, &recorder, 1, {});

// The inference event can still own its input when it allocates its result.
stream_buffer::PoolStorage<2, frameBytes> payloadStorage;
osMemoryPoolId_t payloadPool;

// The display scans these static, immutable images even while the graph parks.
alignas(32) uint16_t stoppedFrame[LCD_PIXELS]
    __attribute__((section(".bss.lcd_frame_buf")));
alignas(32) uint16_t runningFrame[LCD_PIXELS]
    __attribute__((section(".bss.lcd_frame_buf")));

/** @brief Convert an application timeout to an RTOS wait, rounding up. */
uint32_t ticksForMs(uint32_t ms) {
  return (uint64_t{ms} * osKernelGetTickFreq() + 999) / 1000;
}
} // namespace

int hardware_params_init(HardwareParams &hardware, StreamRunState &run) {
  PlaybackLCD::prepareFrames(stoppedFrame, runningFrame);
  const int display = lcd_init_display(stoppedFrame);
  if (display)
    return display;
  appParams.lcd.stoppedFrame = stoppedFrame;
  appParams.lcd.runningFrame = runningFrame;

  hardware.model = hardware_load_model();
  if (!hardware.model)
    return CG_INIT_FAILURE;

  payloadPool = payloadStorage.init("SDS audio payloads");
  if (!payloadPool)
    return CG_MEMORY_ALLOCATION_FAILURE;
  appParams.send.payloadPool = payloadPool;
  appParams.network.payloadPool = payloadPool;
  appParams.record.timeoutTicks = ticksForMs(500);
  appParams.send.timeoutTicks = ticksForMs(1000);

  const int status = service.init(&run);
  if (status != SDS_OK)
    return status;
  hardware.sds = &service.session();
  hardware.service = &service;
  return CG_SUCCESS;
}

void hardware_params_uninit() {
  // An early failure can bypass graph pause, so restore the idle page after
  // both workers have exited. Static storage keeps it available for scanout.
  if (appParams.lcd.stoppedFrame)
    lcd_present(appParams.lcd.stoppedFrame);
  service.uninit();
  if (payloadPool)
    osMemoryPoolDelete(payloadPool);
  payloadPool = nullptr;
  appParams.send.payloadPool = nullptr;
  appParams.network.payloadPool = nullptr;
  appParams.lcd.stoppedFrame = nullptr;
  appParams.lcd.runningFrame = nullptr;
}
