// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "camera_letterbox.hpp"

#include "board_nodes.h"
#include "retinaface_model.hpp"
#include <algorithm>

void retinaface_camera_letterbox(const uint16_t *sensor, uint16_t *square) {
  static_assert(BOARD_CAMERA_WIDTH == 2 * RETINAFACE_EDGE &&
                BOARD_CAMERA_HEIGHT % 2 == 0);
  constexpr unsigned view_width = BOARD_CAMERA_HEIGHT / 2;
  constexpr unsigned pad = (RETINAFACE_EDGE - view_width) / 2;
  static_assert(2 * pad + view_width == RETINAFACE_EDGE);
  for (unsigned y = 0; y < RETINAFACE_EDGE; ++y) {
    uint16_t *row = square + y * RETINAFACE_EDGE;
    std::fill_n(row, pad, 0);
    // Rotate clockwise on the decimated grid to match the camera mount.
    for (unsigned x = 0; x < view_width; ++x) {
      const unsigned sensor_row = 2 * (view_width - 1 - x);
      row[pad + x] = sensor[sensor_row * BOARD_CAMERA_WIDTH + 2 * y];
    }
    std::fill_n(row + pad + view_width, pad, 0);
  }
}
