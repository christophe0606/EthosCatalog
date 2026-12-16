// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "BufferEvent.hpp"
#include "StreamRunState.hpp"
#include "board_nodes.h"
#include "cmsis_os2.h"
#include "retinaface_image_config.hpp"
#include "retinaface_model.hpp"
#include "se_services_port.h"

#include <cstring>

// The generated graph selects which input peripheral owns the frame buffer.
#ifdef STREAM_APP_USES_SDS
int retinaface_sds_init(HardwareParams &hardware);
void retinaface_sds_uninit(HardwareParams &hardware);
#endif
#ifndef STREAM_APP_USES_SDS_PLAYBACK
#include "CameraCaptureSession.hpp"
#endif

extern "C" {
volatile RetinaFaceStats retinaface_stats;
}
namespace {
constexpr unsigned lcd_native_width = 480;
StreamRunState run;
alignas(32) uint16_t framebuffers[2][LCD_PIXELS]
    __attribute__((section(".bss.retinaface_lcd")));
alignas(32) RetinaFaceInput input
    __attribute__((section(".bss.retinaface_app")));
stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) +
                                  RETINAFACE_PIXELS * sizeof(uint16_t)>
    pictureStorage __attribute__((section(".bss.ai_pool")));
stream_buffer::PoolStorage<2, RETINAFACE_MAX_BOXES * sizeof(ScoredBox)>
    boxStorage __attribute__((section(".bss.retinaface_app")));
stream_buffer::PoolStorage<1, RETINAFACE_HEAD_COUNT * sizeof(RetinaFaceHead)>
    headStorage;
#ifndef STREAM_APP_USES_SDS_PLAYBACK
static_assert(BOARD_CAMERA_WIDTH == 640 && BOARD_CAMERA_HEIGHT == 480);
alignas(32) std::byte
    camera_buffer[CameraCaptureSession::storageBytes(BOARD_CAMERA_BYTES)]
    __attribute__((section(".bss.retinaface_app")));
CameraCaptureSession camera;
#endif
} // namespace

/** @brief Power the LCD framebuffer memory before the demo clears it. */
extern "C" int app_prepare(void) {
  run_profile_t profile{};
  uint32_t service_error = 0;
  if (SERVICES_get_run_cfg(se_services_s_handle, &profile, &service_error) !=
          SERVICES_REQ_SUCCESS ||
      service_error) {
    return CG_INIT_FAILURE;
  }
  if (!(profile.memory_blocks & SRAM1_MASK)) {
    profile.memory_blocks |= SRAM1_MASK;
    if (SERVICES_set_run_cfg(se_services_s_handle, &profile, &service_error) !=
            SERVICES_REQ_SUCCESS ||
        service_error) {
      return CG_INIT_FAILURE;
    }
  }
  return CG_SUCCESS;
}

extern "C" int hardware_params_init(HardwareParams *hardware) {
  int result = retinaface_load(&hardware->model);
  if (result)
    return result;
  std::memset(framebuffers, 0, sizeof(framebuffers));
  // Later swaps clean only the preview rectangle. Publish the second
  // buffer's black margins to scanout DMA before its first use.
  SCB_CleanDCache_by_Addr(reinterpret_cast<uint32_t *>(framebuffers[1]),
                          sizeof(framebuffers[1]));
  __DSB();
  // The display driver reapplies the run profile. Keep the SRAM1 aperture
  // powered for scanout, camera buffers and model input.
  result =
      lcd_init_display_window(framebuffers[0], 0, lcd_native_width, SRAM1_MASK);
  if (result)
    return result;
  hardware->framebuffers[0] = framebuffers[0];
  hardware->framebuffers[1] = framebuffers[1];
  hardware->input = &input;
  hardware->run = &run;
  hardware->stats = &retinaface_stats;
  retinaface_stats.timer_hz = osKernelGetSysTimerFreq();
  retinaface_stats.tick_hz = osKernelGetTickFreq();
  appParams.preprocess.pool = pictureStorage.init("RetinaFace RGB565");
  appParams.inference.headPool = headStorage.init("RetinaFace head views");
  appParams.postprocess.pool = boxStorage.init("RetinaFace boxes");
  if (!appParams.preprocess.pool || !appParams.inference.headPool ||
      !appParams.postprocess.pool)
    return CG_MEMORY_ALLOCATION_FAILURE;
#ifndef STREAM_APP_USES_SDS_PLAYBACK
  hardware->camera = &camera;
  const uint32_t tick_hz = osKernelGetTickFreq();
  result =
      camera.init(camera_buffer, sizeof(camera_buffer), tick_hz / 2, tick_hz);
  if (result)
    return result;
#endif
#ifdef STREAM_APP_USES_SDS
  return retinaface_sds_init(*hardware);
#else
  return CG_SUCCESS;
#endif
}

extern "C" void hardware_params_uninit(HardwareParams *hardware) {
#ifdef STREAM_APP_USES_SDS
  retinaface_sds_uninit(*hardware);
#endif
#ifndef STREAM_APP_USES_SDS_PLAYBACK
  retinaface_stats.source_status = camera.progress().status;
  camera.uninit();
#endif
  for (auto *pool : {&appParams.preprocess.pool, &appParams.inference.headPool,
                     &appParams.postprocess.pool}) {
    if (*pool)
      osMemoryPoolDelete(*pool);
    *pool = nullptr;
  }
  *hardware = {};
}
