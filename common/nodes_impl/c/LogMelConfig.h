// SPDX-License-Identifier: Apache-2.0
#pragma once

/** @brief Log-mel dimensions and read-only tables for one frontend instance. */
typedef struct log_mel_config {
  unsigned frame_samples, fft_length, bands;
  const float *window, *weights;
  float offset;
} log_mel_config_t;
