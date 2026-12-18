// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "../PlaybackLCD.hpp"

#include "board_nodes.h"

namespace {
constexpr unsigned width = 800;
constexpr unsigned height = 480;
constexpr unsigned glyphWidth = 5;
constexpr unsigned glyphHeight = 7;
constexpr unsigned scale = 6;
constexpr unsigned pitch = (glyphWidth + 1) * scale;
static_assert(width * height == LCD_PIXELS);

using Glyph = std::array<uint8_t, glyphHeight>;

/** @brief Five-bit rows for the glyphs used by the two playback status pages.
 */
Glyph glyphFor(char c) {
  switch (c) {
  case 'P':
    return {30, 17, 17, 30, 16, 16, 16};
  case 'a':
    return {0, 0, 14, 1, 15, 17, 15};
  case 'b':
    return {16, 16, 30, 17, 17, 17, 30};
  case 'c':
    return {0, 0, 14, 17, 16, 17, 14};
  case 'd':
    return {1, 1, 15, 17, 17, 17, 15};
  case 'e':
    return {0, 0, 14, 17, 31, 16, 14};
  case 'g':
    return {0, 0, 15, 17, 15, 1, 14};
  case 'i':
    return {4, 0, 12, 4, 4, 4, 14};
  case 'k':
    return {16, 16, 18, 20, 24, 20, 18};
  case 'l':
    return {12, 4, 4, 4, 4, 4, 14};
  case 'n':
    return {0, 0, 30, 17, 17, 17, 17};
  case 'o':
    return {0, 0, 14, 17, 17, 17, 14};
  case 'p':
    return {0, 0, 30, 17, 30, 16, 16};
  case 'r':
    return {0, 0, 22, 25, 16, 16, 16};
  case 's':
    return {0, 0, 15, 16, 14, 1, 30};
  case 't':
    return {4, 4, 31, 4, 4, 5, 2};
  case 'u':
    return {0, 0, 17, 17, 17, 19, 13};
  case 'y':
    return {0, 0, 17, 17, 15, 1, 14};
  default:
    return {};
  }
}

/** @brief Render landscape coordinates into native portrait scanout order. */
template <size_t N> void render(uint16_t *frame, const char (&text)[N]) {
  constexpr unsigned length = N - 1;
  constexpr unsigned textWidth = length * pitch - scale;
  constexpr unsigned left = (width - textWidth) / 2;
  constexpr unsigned top = (height - glyphHeight * scale) / 2;
  std::fill_n(frame, LCD_PIXELS, uint16_t{0x0862});

  for (unsigned i = 0; i < length; ++i) {
    const auto glyph = glyphFor(text[i]);
    for (unsigned row = 0; row < glyphHeight; ++row) {
      for (unsigned col = 0; col < glyphWidth; ++col) {
        if (!(glyph[row] & (1U << (glyphWidth - 1 - col))))
          continue;
        const unsigned x = left + i * pitch + col * scale;
        const unsigned y = top + row * scale;
        for (unsigned dx = 0; dx < scale; ++dx) {
          for (unsigned dy = 0; dy < scale; ++dy) {
            // Invert the board touch transform: native (479 - y, x).
            frame[(x + dx) * height + height - 1 - (y + dy)] = 0xffff;
          }
        }
      }
    }
  }
}
} // namespace

void PlaybackLCD::prepareFrames(uint16_t *stopped, uint16_t *running) {
  render(stopped, "Playback stopped");
  render(running, "Playback running");
}

cg_status PlaybackLCD::init() {
  return stopped_ && running_ && stopped_ != running_ ? CG_SUCCESS
                                                      : CG_INIT_FAILURE;
}

int PlaybackLCD::pause() {
  return lcd_present(stopped_) == 0 ? CG_SUCCESS : CG_OS_ERROR;
}

int PlaybackLCD::resume() {
  return lcd_present(running_) == 0 ? CG_SUCCESS : CG_RESUME_FAILURE;
}
