// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "ocria_image.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace ocria {
namespace {

static_assert(mask_pixels <= std::numeric_limits<std::uint16_t>::max());

float red(std::uint16_t pixel) { return ((pixel >> 11) & 31) * (1.0f / 31); }

float green(std::uint16_t pixel) { return ((pixel >> 5) & 63) * (1.0f / 63); }

float blue(std::uint16_t pixel) { return (pixel & 31) * (1.0f / 31); }

float luma(std::uint16_t pixel) {
  return 0.299f * red(pixel) + 0.587f * green(pixel) + 0.114f * blue(pixel);
}

/** Visit a mask pixel only once so the queue holds at most one mask. */
void enqueue(BoxWorkspace &workspace, int index, std::size_t &tail) {
  if (workspace.pending[index]) {
    workspace.pending[index] = 0;
    workspace.queue[tail++] = static_cast<std::uint16_t>(index);
  }
}

TextBox component(BoxWorkspace &workspace, int start) {
  const int start_x = start % mask_edge;
  const int start_y = start / mask_edge;
  TextBox bounds{start_x, start_y, start_x + 1, start_y + 1};
  std::size_t tail = 0;
  enqueue(workspace, start, tail);

  for (std::size_t head = 0; head < tail; ++head) {
    const int x = workspace.queue[head] % mask_edge;
    const int y = workspace.queue[head] / mask_edge;
    bounds.left = std::min(bounds.left, x);
    bounds.top = std::min(bounds.top, y);
    bounds.right = std::max(bounds.right, x + 1);
    bounds.bottom = std::max(bounds.bottom, y + 1);

    for (int row = std::max(y - 1, 0); row <= std::min(y + 1, mask_edge - 1);
         ++row) {
      for (int col = std::max(x - 1, 0); col <= std::min(x + 1, mask_edge - 1);
           ++col) {
        enqueue(workspace, row * mask_edge + col, tail);
      }
    }
  }
  return bounds;
}

float interpolate(float a, float b, float fraction) {
  return a + (b - a) * fraction;
}

} // namespace

void detector_input(const std::uint16_t *image, float *input,
                    DetectorLayout layout) {
  if (layout == DetectorLayout::interleaved) {
    for (int i = 0; i < image_pixels; ++i) {
      input[3 * i] = red(image[i]);
      input[3 * i + 1] = green(image[i]);
      input[3 * i + 2] = blue(image[i]);
    }
    return;
  }
  for (int i = 0; i < image_pixels; ++i) {
    input[i] = red(image[i]);
    input[image_pixels + i] = green(image[i]);
    input[2 * image_pixels + i] = blue(image[i]);
  }
}

std::size_t text_boxes(const float *probabilities, BoxWorkspace &workspace,
                       TextBox *boxes, std::size_t capacity) {
  if (capacity == 0) {
    return 0;
  }
  for (int i = 0; i < mask_pixels; ++i) {
    workspace.pending[i] = probabilities[i] >= text_threshold;
  }

  std::size_t count = 0;
  for (int i = 0; i < mask_pixels && count < capacity; ++i) {
    if (!workspace.pending[i]) {
      continue;
    }
    const auto box = component(workspace, i);
    const int height = box.bottom - box.top;
    if (box.right - box.left < 5 || height < 4) {
      continue;
    }

    // The map has stride two. Use a crop margin proportional to line height.
    const int margin = std::max(4, height * 7 / 10);
    boxes[count++] = {std::max(0, 2 * box.left - margin),
                      std::max(0, 2 * box.top - margin),
                      std::min(image_edge, 2 * box.right + margin),
                      std::min(image_edge, 2 * box.bottom + margin)};
  }
  std::sort(boxes, boxes + count, [](const TextBox &a, const TextBox &b) {
    return a.top < b.top || (a.top == b.top && a.left < b.left);
  });
  return count;
}

bool recognizer_input(const std::uint16_t *image, const TextBox &box,
                      float *input) {
  if (box.left < 0 || box.top < 0 || box.right > image_edge ||
      box.bottom > image_edge || box.right <= box.left ||
      box.bottom <= box.top) {
    return false;
  }
  const int width = box.right - box.left;
  const int height = box.bottom - box.top;
  const int resized_width =
      std::clamp((line_height * width + height / 2) / height, 1, line_width);
  const float scale_x = static_cast<float>(width) / resized_width;
  const float scale_y = static_cast<float>(height) / line_height;

  for (int row = 0; row < line_height; ++row) {
    const float y = std::clamp((row + 0.5f) * scale_y - 0.5f, 0.0f,
                               static_cast<float>(height - 1));
    const int top = static_cast<int>(y);
    const int bottom = std::min(top + 1, height - 1);
    const auto *upper = image + (box.top + top) * image_edge + box.left;
    const auto *lower = image + (box.top + bottom) * image_edge + box.left;
    auto *line = input + row * line_width;
    for (int col = 0; col < resized_width; ++col) {
      const float x = std::clamp((col + 0.5f) * scale_x - 0.5f, 0.0f,
                                 static_cast<float>(width - 1));
      const int left = static_cast<int>(x);
      const int right = std::min(left + 1, width - 1);
      const float upper_luma =
          interpolate(luma(upper[left]), luma(upper[right]), x - left);
      const float lower_luma =
          interpolate(luma(lower[left]), luma(lower[right]), x - left);
      line[col] = 2 * interpolate(upper_luma, lower_luma, y - top) - 1;
    }
    std::fill(line + resized_width, line + line_width, 1.0f);
  }
  return true;
}

std::size_t decode_line(const float *scores, const char *const *charset,
                        char *text, std::size_t capacity) {
  if (capacity == 0) {
    return 0;
  }
  std::size_t written = 0;
  int previous = 0;
  for (int step = 0; step < token_steps; ++step) {
    int best = 0;
    for (int token = 1; token < token_classes; ++token) {
      if (scores[token * token_steps + step] >
          scores[best * token_steps + step]) {
        best = token;
      }
    }
    if (best != 0 && best != previous) {
      const char *entry = charset[best - 1];
      const std::size_t bytes = std::strlen(entry);
      if (bytes >= capacity - written) {
        break;
      }
      std::memcpy(text + written, entry, bytes);
      written += bytes;
    }
    previous = best;
  }
  text[written] = '\0';
  return written;
}

} // namespace ocria
