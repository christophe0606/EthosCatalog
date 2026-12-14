// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace arm::embedded {
class EmbeddedModule;
}
struct RpsModel;

constexpr uint32_t RPS_IMAGE_EDGE = 224;
constexpr uint32_t RPS_IMAGE_BYTES = RPS_IMAGE_EDGE * RPS_IMAGE_EDGE * 3;
constexpr uint32_t RPS_SCORE_COUNT = 4;
constexpr uint32_t RPS_RESULT_BYTES = 120;
constexpr uint32_t RPS_RAW_OUTPUT_BYTES = 16;

/** @brief Load and verify the fixed Ethos-U85 program. */
int rps_load(RpsModel *&model);
arm::embedded::EmbeddedModule &rps_module(RpsModel &model);

/** @brief Normalize HWC RGB888 and quantize to planar NCHW signed int8. */
void rps_prepare_input(const uint8_t *pixels, int8_t *input);

/** @brief Invoke forward on an aligned input and copy the four signed logits.
 */
int rps_forward(RpsModel &model, const int8_t *input, int8_t (&logits)[4],
                uint32_t *ticks = nullptr);

/** @brief Format the scores, classification metadata and padded raw tensor for
 * SDS. */
void rps_format_outputs(const int8_t (&logits)[4], float *scores,
                        uint8_t *result, uint8_t *rawOutput);

/** @brief Run the complete RGB888 classification pipeline for one SDS record.
 */
int rps_classify(RpsModel &model, const uint8_t *pixels, float *scores,
                 uint8_t *result, uint8_t *rawOutput);
