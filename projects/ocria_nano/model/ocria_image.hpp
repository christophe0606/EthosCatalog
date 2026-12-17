// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ocria {

inline constexpr int image_edge = 320;
inline constexpr int image_pixels = image_edge * image_edge;
inline constexpr int mask_edge = image_edge / 2;
inline constexpr int mask_pixels = mask_edge * mask_edge;
inline constexpr int line_height = 48;
inline constexpr int line_width = 320;
inline constexpr int token_classes = 819;
inline constexpr int token_steps = 80;
inline constexpr float text_threshold = 0.55f;

/** Rectangle in input image pixels with an exclusive right and bottom edge. */
struct TextBox {
  int left, top, right, bottom;
};

/** Scratch storage for an eight-connected flood fill of the detector mask. */
struct BoxWorkspace {
  std::array<std::uint16_t, mask_pixels> queue;
  std::array<std::uint8_t, mask_pixels> pending;
};

/** Physical order for the detector tensor with logical shape [1, 3, H, W]. */
enum class DetectorLayout { planar, interleaved };

/** Fill the float32 detector buffer in the order required by the model. */
void detector_input(const std::uint16_t *image, float *input,
                    DetectorLayout layout);

/** Store up to capacity text-line rectangles in top-to-bottom, left-to-right
 * order. */
std::size_t text_boxes(const float *probabilities, BoxWorkspace &workspace,
                       TextBox *boxes, std::size_t capacity);

/** Resize a valid, in-bounds crop to a normalized gray line with white padding.
 */
bool recognizer_input(const std::uint16_t *image, const TextBox &box,
                      float *input);

/** Collapse the CTC scores into a null-terminated UTF-8 line, returning its
 * byte count. */
std::size_t decode_line(const float *scores, const char *const *charset,
                        char *text, std::size_t capacity);

} // namespace ocria
