// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "retinaface_model.hpp"

#define CMSIS_STREAM_C_ONLY
#include "nodes_impl/c/NonMaximumSuppression.hpp"

#include <cmath>

uint32_t retinaface_decode(const RetinaFaceHead *heads, ScoredBox *work,
                           ScoredBox *output) {
  // The reference's pairwise softmax reduces to sigmoid(foreground -
  // background).
  constexpr float face_logit_threshold = 0.4054651081f; // log(0.6 / 0.4)
  constexpr float nms_threshold = 0.4f;
  uint32_t count = 0;
  for (unsigned level = 0; level < RETINAFACE_HEAD_COUNT; ++level) {
    const unsigned edge = 40U >> level;
    const unsigned stride = 8U << level;
    for (unsigned y = 0; y < edge; ++y) {
      for (unsigned x = 0; x < edge; ++x) {
        const unsigned index = 2 * (y * edge + x);
        for (unsigned anchor = 0; anchor < 2; ++anchor) {
          const auto *logits = heads[level].logits + 2 * (index + anchor);
          const float score_logit = logits[1] - logits[0];
          if (!(score_logit >= face_logit_threshold))
            continue;
          const auto *delta = heads[level].deltas + 4 * (index + anchor);
          const float prior = static_cast<float>(16U << (2 * level + anchor));
          const float cx =
              (static_cast<float>(x) + 0.5f) * stride + delta[0] * prior * 0.1f;
          const float cy =
              (static_cast<float>(y) + 0.5f) * stride + delta[1] * prior * 0.1f;
          const float half_width = std::exp(delta[2] * 0.2f) * prior * 0.5f;
          const float half_height = std::exp(delta[3] * 0.2f) * prior * 0.5f;
          const float score = 1.0f / (1.0f + std::exp(-score_logit));
          // Adding one to the maxima preserves upstream inclusive IoU in the
          // shared NMS.
          work[count++] = {cx - half_width, cy - half_height,
                           cx + half_width + 1.0f, cy + half_height + 1.0f,
                           score};
        }
      }
    }
  }
  uint32_t keep = 0;
  scored_box_nms(work, count, nms_threshold, work, output, RETINAFACE_MAX_BOXES,
                 &keep);
  return keep;
}
