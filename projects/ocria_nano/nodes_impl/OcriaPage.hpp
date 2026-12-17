// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ocria_demo_limits.h"
#include "ocria_image.hpp"

namespace ocria {

inline constexpr uint32_t detail_jobs = 6;
inline constexpr uint32_t fast_job = detail_jobs;
inline constexpr int page_mask_width = OCRIA_PAGE_WIDTH / 2;
inline constexpr int page_mask_height = OCRIA_PAGE_HEIGHT / 2;
inline constexpr int page_mask_cells = page_mask_width * page_mask_height;

/** Eight-connected component scratch, sized for a fully positive page. */
struct PageWorkspace {
  std::array<uint8_t, page_mask_cells> pending;
  std::array<uint32_t, page_mask_cells> queue;
};

/** Bounded page-coordinate box list carried by a BufferPtr. */
struct PageBoxes {
  uint32_t count;
  std::array<TextBox, OCRIA_MAX_LINES> boxes;
};

/** Stage one detector tile or the fast letterbox in interleaved RGB order.
 * The source is a validated full-size page and stride is in RGB565 pixels.
 */
void stage_detector(const uint16_t *pixels, size_t stride, uint32_t job,
                    float *input);

/** Copy one detector result into its owned region of the page mask.
 * Detail jobs jointly overwrite the entire grid. Fast mode uses a compact
 * mask containing only the unpadded content rows.
 */
void stage_mask(const float *probabilities, uint32_t job,
                PageWorkspace &workspace);

/** Consume the assembled mask and return up to 16 boxes in reading order. */
void page_boxes(PageWorkspace &workspace, bool fast, PageBoxes &result);

/** Validate a crop against its page dimensions and stage normalized luma.
 * The source row stride is in RGB565 pixels.
 */
bool stage_crop(const uint16_t *pixels, int width, int height, size_t stride,
                const TextBox &box, float *input);

/** Draw the clipped boxes on a writable landscape SDS frame. */
void draw_boxes(uint16_t *pixels, size_t stride, const PageBoxes &page);

/** Rotate the annotated landscape page into the native LCD scanout. */
void rotate_page(uint16_t *back, const uint16_t *pixels, size_t stride);

} // namespace ocria
