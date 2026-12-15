// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "BufferEvent.hpp"
#include "app_config.hpp"
#include "board_nodes.h"
#include "nodes_impl/rps_display.hpp"
#include "nodes_impl/rps_model.hpp"
#include "sds_nodes/SdsRunService.hpp"
#include <iterator>

#ifndef STREAM_APP_USES_SDS_PLAYBACK
#include "CameraCaptureSession.hpp"
#include "se_services_port.h"
#endif

namespace {
constexpr uint32_t SDS_FLAG_RECORD_EXTRA_OUTPUTS = 1U << 5;
// The recorder and display consume the shared model frame before the next crop.
stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) + RPS_IMAGE_BYTES>
    inputStorage __attribute__((section(".bss.ai_pool")));
stream_buffer::PoolStorage<3, RPS_RESULT_BYTES> outputStorage;
alignas(32) uint8_t scoresRing[2048], resultRing[4096], rawRing[2048];

#ifdef STREAM_APP_USES_SDS_PLAYBACK
constexpr bool live = false;
// The input ring must be able to hold at least one complete RGB888 record.
alignas(32) uint8_t playbackRing[2 * RPS_IMAGE_BYTES + 2048]
    __attribute__((section(".bss.ai_pool")));
SdsSession::Endpoint playback{"ML_In", playbackRing, sizeof(playbackRing)};
#else
constexpr bool live = true;
alignas(32) std::byte
    cameraBuffer[CameraCaptureSession::storageBytes(BOARD_CAMERA_BYTES)]
    __attribute__((section(".bss.ai_pool")));
// Keep CPU-only camera buffers in SRAM1 to leave SRAM0 for capture DMA and the
// NPU.
stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) + BOARD_CAMERA_BYTES>
    rotatedStorage __attribute__((section(".bss.rps_camera")));
alignas(32) uint8_t cameraRing[2 * BOARD_CAMERA_BYTES + 2048]
    __attribute__((section(".bss.rps_camera")));
// Buffer two complete model-input frames, including their SDS record headers.
alignas(32) uint8_t modelInputRing[2 * RPS_IMAGE_BYTES + 2048]
    __attribute__((section(".bss.rps_camera")));
CameraCaptureSession camera;
#endif

SdsSession::Endpoint outputs[]{
    {"ML_Out", scoresRing, sizeof(scoresRing)},
    {"ML_Result", resultRing, sizeof(resultRing), nullptr,
     SDS_FLAG_RECORD_EXTRA_OUTPUTS},
    {"ML_RawOutput", rawRing, sizeof(rawRing), nullptr,
     SDS_FLAG_RECORD_EXTRA_OUTPUTS},
#ifndef STREAM_APP_USES_SDS_PLAYBACK
    {"Camera", cameraRing, sizeof(cameraRing)},
    {"ML_In", modelInputRing, sizeof(modelInputRing)},
#endif
};

#ifdef STREAM_APP_USES_SDS_PLAYBACK
class PlaybackService final : public SdsRunService {
public:
  PlaybackService()
      : SdsRunService(&playback, outputs, std::size(outputs), config()) {}

private:
  static Config config() {
    Config config;
    // Wait for the SDSIO Server's asynchronous playlist step flags.
    config.playbackFlagSettleMs = 250;
    return config;
  }

  /** @brief Consume the F flag after the session has latched its recorder
   * selection. */
  void onRunStarted() override {
    sdsFlagsModify(0, SDS_FLAG_RECORD_EXTRA_OUTPUTS);
  }
};
PlaybackService service;
#else
SdsRunService::Config liveConfig() {
  SdsRunService::Config config;
  config.clearFlagsOnClose = SDS_FLAG_RECORD_EXTRA_OUTPUTS;
  return config;
}
SdsRunService service(nullptr, outputs, std::size(outputs), liveConfig());
#endif
} // namespace

int hardware_params_init(HardwareParams &hardware, StreamRunState &run) {
  const int load = rps_load(hardware.model);
  if (load)
    return load;
#ifdef STREAM_APP_USES_SDS_PLAYBACK
  const int display = rps_display_init();
#else
  const int display = rps_display_init(SRAM1_MASK);
#endif
  if (display)
    return display;

  // Both graph variants use a single RGB888 pool for the model input image.
#ifdef STREAM_APP_USES_SDS_PLAYBACK
  auto &input = appParams.replay;
#else
  auto &input = appParams.center_crop_resize;
#endif
  input.pool = inputStorage.init("RPS RGB888");
  appParams.inference.outputPool = outputStorage.init("RPS output");
  if (!input.pool || !appParams.inference.outputPool)
    return CG_MEMORY_ALLOCATION_FAILURE;

  const auto tickHz = osKernelGetTickFreq();
#ifdef STREAM_APP_USES_SDS_PLAYBACK
  input.pictureBytes = RPS_IMAGE_BYTES;
  input.playback.timeoutTicks = 2 * tickHz;
  input.format = IMAGE_FORMAT_RGB888;
  input.width = input.height = RPS_IMAGE_EDGE;
#else
  const int cameraStatus =
      camera.init(cameraBuffer, sizeof(cameraBuffer), tickHz / 2);
  if (cameraStatus)
    return cameraStatus;
  appParams.rotate_clockwise.pool = rotatedStorage.init("RPS upright RGB565");
  if (!appParams.rotate_clockwise.pool)
    return CG_MEMORY_ALLOCATION_FAILURE;
  hardware.camera = &camera;
#endif

  const int status = service.init(&run);
  if (status != SDS_OK)
    return status;
  hardware.sds = &service.session();
  hardware.service = &service;
  const auto timeout = live ? 0 : (tickHz + 1) / 2;
  appParams.ml_out.recordBytes = sizeof(float) * RPS_SCORE_COUNT;
  appParams.ml_result.recordBytes = RPS_RESULT_BYTES;
  appParams.ml_raw_output.recordBytes = RPS_RAW_OUTPUT_BYTES;
  appParams.ml_out.timeoutTicks = timeout;
  appParams.ml_result.timeoutTicks = timeout;
  appParams.ml_raw_output.timeoutTicks = timeout;
#ifndef STREAM_APP_USES_SDS_PLAYBACK
  appParams.camera_record.pictureBytes = BOARD_CAMERA_BYTES;
  appParams.camera_record.format = IMAGE_FORMAT_RGB565;
  appParams.ml_in.pictureBytes = RPS_IMAGE_BYTES;
  appParams.ml_in.format = IMAGE_FORMAT_RGB888;
#endif
  return SDS_OK;
}

void hardware_params_uninit() {
  service.uninit();
#ifndef STREAM_APP_USES_SDS_PLAYBACK
  camera.uninit();
#endif
#ifdef STREAM_APP_USES_SDS_PLAYBACK
  auto pools = {&appParams.replay.pool, &appParams.inference.outputPool};
#else
  auto pools = {&appParams.center_crop_resize.pool,
                &appParams.inference.outputPool,
                &appParams.rotate_clockwise.pool};
#endif
  for (auto *pool : pools) {
    if (*pool)
      osMemoryPoolDelete(*pool);
    *pool = nullptr;
  }
}
