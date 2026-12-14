// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "rps_display.hpp"

#include "board_nodes.h"
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {
constexpr unsigned panelWidth = 800;
constexpr unsigned panelHeight = 480;
constexpr unsigned viewportHeight =
    448; // Packed native CDC layer, centered vertically.
constexpr unsigned edge = 224;
constexpr unsigned preview = 416;
constexpr unsigned previewX = (panelWidth - preview) / 2;
constexpr unsigned previewY = (viewportHeight - preview) / 2;
constexpr unsigned textScale = 3;
constexpr uint16_t frameColor = 0x07ff;
alignas(32) uint16_t framebuffers[2][panelWidth * viewportHeight]
    __attribute__((section(".bss.lcd_frame_buf")));
unsigned back = 1;

// Rows of a compact 5x7 font for the class names, score and percent sign.
constexpr char glyphs[] = "0123456789ACEIKNOPRSUW%DMY";
constexpr uint8_t rows[][7]{
    {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
    {14, 17, 1, 2, 4, 8, 31},     {30, 1, 1, 14, 1, 1, 30},
    {2, 6, 10, 18, 31, 2, 2},     {31, 16, 30, 1, 1, 17, 14},
    {6, 8, 16, 30, 17, 17, 14},   {31, 1, 2, 4, 8, 8, 8},
    {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12},
    {14, 17, 17, 31, 17, 17, 17}, {14, 17, 16, 16, 16, 17, 14},
    {31, 16, 16, 30, 16, 16, 31}, {14, 4, 4, 4, 4, 4, 14},
    {17, 18, 20, 24, 20, 18, 17}, {17, 25, 21, 19, 17, 17, 17},
    {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16},
    {30, 17, 17, 30, 20, 18, 17}, {15, 16, 16, 14, 1, 1, 30},
    {17, 17, 17, 17, 17, 17, 14}, {17, 17, 17, 21, 21, 21, 10},
    {17, 2, 4, 8, 17, 0, 0},      {30, 17, 17, 17, 17, 17, 30},
    {17, 27, 21, 21, 17, 17, 17}, {17, 17, 10, 4, 4, 4, 4},
};
static_assert(sizeof(glyphs) - 1 == std::size(rows));

/** @brief Rotate landscape coordinates into the DevKit-E8 panel's native
 * scanout. */
uint16_t &pixel(uint16_t *frame, unsigned x, unsigned y) {
  return frame[x * viewportHeight + viewportHeight - 1 - y];
}

void fill(uint16_t *frame, unsigned left, unsigned top, unsigned width,
          unsigned height, uint16_t color) {
  for (unsigned x = left; x < left + width; ++x) {
    for (unsigned y = top; y < top + height; ++y)
      pixel(frame, x, y) = color;
  }
}

void drawBorder(uint16_t *frame) {
  constexpr unsigned thickness = 3;
  fill(frame, previewX, previewY, preview, thickness, frameColor);
  fill(frame, previewX, previewY + preview - thickness, preview, thickness,
       frameColor);
  fill(frame, previewX, previewY, thickness, preview, frameColor);
  fill(frame, previewX + preview - thickness, previewY, thickness, preview,
       frameColor);
}

void drawLabel(uint16_t *frame, const char *text, unsigned length,
               unsigned baseline) {
  constexpr unsigned advance = 6 * textScale;
  unsigned x = (panelWidth - length * advance) / 2;
  fill(frame, x - 12, baseline - 7, length * advance + 24, 7 * textScale + 14,
       0);
  for (const char *c = text; *c; ++c, x += advance) {
    const auto *glyph = std::strchr(glyphs, *c);
    for (unsigned y = 0; y < 7 * textScale; ++y) {
      const auto mask = glyph ? rows[glyph - glyphs][y / textScale] : 0;
      for (unsigned col = 0; col < advance; ++col) {
        const bool lit =
            col < 5 * textScale && (mask & (16 >> (col / textScale)));
        pixel(frame, x + col, baseline + y) = lit ? 0xffff : 0;
      }
    }
  }
}

int present(uint16_t *frame) {
  const int status = lcd_present(frame);
  if (!status)
    back ^= 1U;
  return status;
}
} // namespace

int rps_display_init(uint32_t extraMemoryBlocks) {
  std::memset(framebuffers, 0, sizeof(framebuffers));
  back = 1;
  drawBorder(framebuffers[0]);
  drawLabel(framebuffers[0], "READY", 5, (viewportHeight - 7 * textScale) / 2);
  // Program an explicit packed RGB565 overlay with opaque blending. This is
  // the same CDC layer path used by the RetinaFace DevKit-E8 preview.
  return lcd_init_display_window(framebuffers[0],
                                 (panelHeight - viewportHeight) / 2,
                                 viewportHeight, extraMemoryBlocks);
}

int rps_display_frame(const uint8_t *pixels, const uint8_t *result) {
  auto *frame = framebuffers[back];
  for (unsigned x = 0; x < preview; ++x) {
    const unsigned sourceX = x * edge / preview;
    for (unsigned y = 0; y < preview; ++y) {
      const auto *rgb = pixels + 3 * ((y * edge / preview) * edge + sourceX);
      pixel(frame, previewX + x, previewY + y) =
          ((rgb[0] & 0xf8U) << 8) | ((rgb[1] & 0xfcU) << 3) | (rgb[2] >> 3);
    }
  }
  // The classifier observes the whole RGB crop. Frame that crop and place
  // the classification in a consistently readable box over the image.
  drawBorder(frame);
  float confidence;
  std::memcpy(&confidence, result + 104, sizeof(confidence));
  char label[18];
  const int length = std::snprintf(label, sizeof(label), "%.8s %u%%",
                                   reinterpret_cast<const char *>(result),
                                   static_cast<unsigned>(confidence + 0.5f));
  if (length > 0 && length < static_cast<int>(sizeof(label))) {
    drawLabel(frame, label, length, previewY + preview - 7 * textScale - 16);
  }
  return present(frame);
}
