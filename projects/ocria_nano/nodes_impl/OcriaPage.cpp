// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "OcriaPage.hpp"

#include <algorithm>

namespace ocria {
namespace {

constexpr std::array<int, 3> tile_x{0, 240, 480};
constexpr std::array<int, 2> tile_y{0, 160};
constexpr std::array<int, 4> owned_x{0, 280, 520, OCRIA_PAGE_WIDTH};
constexpr std::array<int, 3> owned_y{0, 240, OCRIA_PAGE_HEIGHT};
static_assert(tile_x.size() * tile_y.size() == detail_jobs);

constexpr int fast_height = 192;
constexpr int fast_padding = (image_edge - fast_height) / 2;
constexpr float fast_scale = 2.5f;
constexpr int fast_cell_size = 5;
static_assert(image_edge * fast_scale == OCRIA_PAGE_WIDTH);
static_assert(fast_height * fast_scale == OCRIA_PAGE_HEIGHT);

float red(uint16_t pixel) { return ((pixel >> 11) & 31) * (1.0f / 31); }
float green(uint16_t pixel) { return ((pixel >> 5) & 63) * (1.0f / 63); }
float blue(uint16_t pixel) { return (pixel & 31) * (1.0f / 31); }

float luma(uint16_t pixel) {
  return 0.299f * red(pixel) + 0.587f * green(pixel) + 0.114f * blue(pixel);
}

float interpolate(float a, float b, float fraction) {
  return a + (b - a) * fraction;
}

struct Sample {
  int lower, upper;
  float fraction;
};

/** Map an output center to clamped source centers for bilinear sampling. */
Sample sample(int index, float scale, int length) {
  const float pos =
      std::clamp((index + 0.5f) * scale - 0.5f, 0.0f, float(length - 1));
  const int lower = static_cast<int>(pos);
  return {lower, std::min(lower + 1, length - 1), pos - lower};
}

float bilinear(const uint16_t *upper, const uint16_t *lower, Sample x,
               float fraction_y, float (*channel)(uint16_t)) {
  const float a =
      interpolate(channel(upper[x.lower]), channel(upper[x.upper]), x.fraction);
  const float b =
      interpolate(channel(lower[x.lower]), channel(lower[x.upper]), x.fraction);
  return interpolate(a, b, fraction_y);
}

/** Clear on enqueue so each cell reserves at most one slot in the queue. */
void enqueue(PageWorkspace &workspace, uint32_t index, uint32_t &tail) {
  if (workspace.pending[index]) {
    workspace.pending[index] = 0;
    workspace.queue[tail++] = index;
  }
}

TextBox component(PageWorkspace &workspace, uint32_t start, int width,
                  int height) {
  TextBox bounds{width, height, 0, 0};
  uint32_t tail = 0;
  enqueue(workspace, start, tail);
  for (uint32_t head = 0; head < tail; ++head) {
    const int x = workspace.queue[head] % width;
    const int y = workspace.queue[head] / width;
    bounds.left = std::min(bounds.left, x);
    bounds.top = std::min(bounds.top, y);
    bounds.right = std::max(bounds.right, x + 1);
    bounds.bottom = std::max(bounds.bottom, y + 1);

    for (int row = std::max(y - 1, 0); row <= std::min(y + 1, height - 1);
         ++row) {
      for (int col = std::max(x - 1, 0); col <= std::min(x + 1, width - 1);
           ++col)
        enqueue(workspace, row * width + col, tail);
    }
  }
  return bounds;
}

uint16_t &scanout_pixel(uint16_t *frame, int x, int y) {
  return frame[x * OCRIA_LCD_WIDTH + OCRIA_PAGE_HEIGHT - 1 - y];
}

} // namespace

void stage_detector(const uint16_t *pixels, size_t stride, uint32_t job,
                    float *input) {
  if (job == fast_job) {
    auto *content = input + 3 * image_edge * fast_padding;
    std::fill(input, content, 1.0f);
    for (int row = 0; row < fast_height; ++row) {
      const auto y = sample(row, fast_scale, OCRIA_PAGE_HEIGHT);
      const auto *upper = pixels + y.lower * stride;
      const auto *lower = pixels + y.upper * stride;
      for (int col = 0; col < image_edge; ++col) {
        const auto x = sample(col, fast_scale, OCRIA_PAGE_WIDTH);
        *content++ = bilinear(upper, lower, x, y.fraction, red);
        *content++ = bilinear(upper, lower, x, y.fraction, green);
        *content++ = bilinear(upper, lower, x, y.fraction, blue);
      }
    }
    std::fill(content, input + 3 * image_pixels, 1.0f);
    return;
  }

  const auto *tile = pixels + tile_y[job / tile_x.size()] * stride +
                     tile_x[job % tile_x.size()];
  for (int row = 0; row < image_edge; ++row) {
    for (int col = 0; col < image_edge; ++col) {
      const auto pixel = tile[row * stride + col];
      *input++ = red(pixel);
      *input++ = green(pixel);
      *input++ = blue(pixel);
    }
  }
}

void stage_mask(const float *probabilities, uint32_t job,
                PageWorkspace &workspace) {
  if (job == fast_job) {
    constexpr int content_cells = mask_edge * (fast_height / 2);
    const auto *content = probabilities + mask_edge * (fast_padding / 2);
    for (int i = 0; i < content_cells; ++i)
      workspace.pending[i] = content[i] >= text_threshold;
    return;
  }

  const auto col = job % tile_x.size();
  const auto row = job / tile_x.size();
  const int origin_x = tile_x[col] / 2;
  const int origin_y = tile_y[row] / 2;
  for (int y = owned_y[row] / 2; y < owned_y[row + 1] / 2; ++y) {
    auto *dst = workspace.pending.data() + y * page_mask_width;
    const auto *src = probabilities + (y - origin_y) * mask_edge;
    for (int x = owned_x[col] / 2; x < owned_x[col + 1] / 2; ++x)
      dst[x] = src[x - origin_x] >= text_threshold;
  }
}

void page_boxes(PageWorkspace &workspace, bool fast, PageBoxes &result) {
  const int width = fast ? mask_edge : page_mask_width;
  const int height = fast ? fast_height / 2 : page_mask_height;
  const int cell_size = fast ? fast_cell_size : 2;
  const int min_height = fast ? 2 : 4;

  result.count = 0;
  // Select the first 16 qualifying components in raster order. The crop
  // margin can reorder their top edges, so sort the selected boxes afterward.
  for (int i = 0; i < width * height && result.count < result.boxes.size();
       ++i) {
    if (!workspace.pending[i])
      continue;
    const auto box = component(workspace, i, width, height);
    const int box_height = box.bottom - box.top;
    if (box.right - box.left < 5 || box_height < min_height)
      continue;

    const int model_margin = std::max(4, box_height * 7 / 10);
    // Map the margin from model pixels to page pixels and round outward.
    const int margin = (model_margin * cell_size + 1) / 2;
    result.boxes[result.count++] = {
        std::max(0, cell_size * box.left - margin),
        std::max(0, cell_size * box.top - margin),
        std::min(OCRIA_PAGE_WIDTH, cell_size * box.right + margin),
        std::min(OCRIA_PAGE_HEIGHT, cell_size * box.bottom + margin)};
  }
  std::sort(result.boxes.begin(), result.boxes.begin() + result.count,
            [](const TextBox &a, const TextBox &b) {
              if (a.top != b.top)
                return a.top < b.top;
              if (a.left != b.left)
                return a.left < b.left;
              if (a.bottom != b.bottom)
                return a.bottom < b.bottom;
              return a.right < b.right;
            });
}

bool stage_crop(const uint16_t *pixels, int width, int height, size_t stride,
                const TextBox &box, float *input) {
  if (width <= 0 || height <= 0 || stride < static_cast<size_t>(width) ||
      box.left < 0 || box.top < 0 || box.right > width || box.bottom > height ||
      box.right <= box.left || box.bottom <= box.top)
    return false;

  const int crop_width = box.right - box.left;
  const int crop_height = box.bottom - box.top;
  const int resized_width =
      std::clamp((line_height * crop_width + crop_height / 2) / crop_height, 1,
                 line_width);
  const float scale_x = static_cast<float>(crop_width) / resized_width;
  const float scale_y = static_cast<float>(crop_height) / line_height;
  for (int row = 0; row < line_height; ++row) {
    const auto y = sample(row, scale_y, crop_height);
    const auto *upper = pixels + (box.top + y.lower) * stride + box.left;
    const auto *lower = pixels + (box.top + y.upper) * stride + box.left;
    auto *line = input + row * line_width;
    for (int col = 0; col < resized_width; ++col) {
      const auto x = sample(col, scale_x, crop_width);
      line[col] = 2 * bilinear(upper, lower, x, y.fraction, luma) - 1;
    }
    std::fill(line + resized_width, line + line_width, 1.0f);
  }
  return true;
}

void rotate_page(uint16_t *back, const uint16_t *pixels, size_t stride) {
  // Rotate in strips so each source read uses adjacent RGB565 pixels and
  // the corresponding native scanout rows stay close in the write cache.
  constexpr int stripWidth = 16;
  static_assert(OCRIA_PAGE_WIDTH % stripWidth == 0);
  for (int first = 0; first < OCRIA_PAGE_WIDTH; first += stripWidth) {
    for (int y = OCRIA_PAGE_HEIGHT - 1; y >= 0; --y) {
      const uint16_t *src = pixels + y * stride;
      for (int x = first; x < first + stripWidth; ++x)
        scanout_pixel(back, x, y) = src[x];
    }
  }
}

void draw_boxes(uint16_t *pixels, size_t stride, const PageBoxes &page) {
  constexpr uint16_t outline = 0xf800;
  for (uint32_t i = 0; i < page.count; ++i) {
    const auto &box = page.boxes[i];
    const int left = std::clamp(box.left, 0, OCRIA_PAGE_WIDTH);
    const int top = std::clamp(box.top, 0, OCRIA_PAGE_HEIGHT);
    const int right = std::clamp(box.right, 0, OCRIA_PAGE_WIDTH);
    const int bottom = std::clamp(box.bottom, 0, OCRIA_PAGE_HEIGHT);
    if (left >= right || top >= bottom)
      continue;
    for (int x = left; x < right; ++x) {
      pixels[top * stride + x] = outline;
      pixels[(bottom - 1) * stride + x] = outline;
    }
    for (int y = top; y < bottom; ++y) {
      pixels[y * stride + left] = outline;
      pixels[y * stride + right - 1] = outline;
    }
  }
}

} // namespace ocria
