// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "camera_platform.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "board_nodes.h"
#include "camera_letterbox.hpp"
#include "retinaface_model.hpp"

namespace {
alignas(32) uint16_t camera_frame[BOARD_CAMERA_BYTES / sizeof(uint16_t)]
    __attribute__((section(".bss.retinaface_app")));
alignas(32) uint16_t square_frame[RETINAFACE_PIXELS]
    __attribute__((section(".bss.retinaface_app")));
alignas(32) RetinaFaceInput model_input
    __attribute__((section(".bss.retinaface_app")));
} // namespace

extern "C" {
// The last output addresses remain valid until the next forward pass starts.
const float *volatile retinaface_minimal_logits[RETINAFACE_HEAD_COUNT];
const float *volatile retinaface_minimal_deltas[RETINAFACE_HEAD_COUNT];
volatile int32_t retinaface_minimal_status = 1;
volatile uint32_t retinaface_minimal_captures;
volatile uint32_t retinaface_minimal_forwards;
volatile uint16_t retinaface_minimal_center_pixel;
}

/** Run capture and inference in a single main loop, exposing raw model outputs.
 */
int main() {
  RetinaFaceModel *model = nullptr;
  int status = minimal_camera_init();
  if (!status) {
    status = retinaface_load(&model);
  }
  while (!status) {
    status = minimal_camera_capture(camera_frame);
    if (status) {
      break;
    }
    ++retinaface_minimal_captures;
    retinaface_minimal_center_pixel =
        camera_frame[(BOARD_CAMERA_HEIGHT / 2) * BOARD_CAMERA_WIDTH +
                     BOARD_CAMERA_WIDTH / 2];
    retinaface_camera_letterbox(camera_frame, square_frame);
    retinaface_prepare_input(model, square_frame, &model_input);
    RetinaFaceHead heads[RETINAFACE_HEAD_COUNT];
    status = retinaface_forward(model, &model_input, heads);
    if (!status) {
      for (unsigned level = 0; level < RETINAFACE_HEAD_COUNT; ++level) {
        retinaface_minimal_logits[level] = heads[level].logits;
        retinaface_minimal_deltas[level] = heads[level].deltas;
      }
      ++retinaface_minimal_forwards;
      retinaface_minimal_status = 0;
    }
  }
  retinaface_minimal_status = status;
  for (;;) {
    __WFI();
  }
}
