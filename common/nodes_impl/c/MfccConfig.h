// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

/** @brief MFCC dimensions and read-only tables for one frontend instance. */
typedef struct mfcc_config {
  uint32_t frame_samples, fft_length, mel_filters, features;
  const float *window, *filter_coefficients, *dct;
  const uint32_t *filter_positions, *filter_lengths;
  float log_floor;
} mfcc_config_t;
