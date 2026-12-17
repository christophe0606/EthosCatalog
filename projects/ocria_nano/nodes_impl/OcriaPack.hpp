// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "OcriaEvents.hpp"
#include "app_params.h"

/** Stage one detector input and forward the original page lease. */
class OcriaPack final : public StreamNode {
public:
  OcriaPack(EventQueue *queue, const OcriaPackParams &params)
      : output_(queue), hw_(params.hw_) {}

  cg_status init() final {
    return hw_ && hw_->input && hw_->stats ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      output_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port == 0) {
      return buffer::receiveImage(
          std::move(event), IMAGE_FORMAT_RGB565, [&](BufferPtr picture) {
            const auto job = hw_->stats->fastMode ? ocria::fast_job : 0U;
            return stage(job, std::move(picture));
          });
    }
    if (port == 1 && event.event_id == kDo &&
        event.wellFormed<uint32_t, BufferPtr>()) {
      return event.apply<uint32_t, BufferPtr>(
          [&](uint32_t job, BufferPtr picture) {
            if (job == 0 || job >= ocria::detail_jobs)
              return CG_BUFFER_ERROR;
            return stage(job, std::move(picture));
          });
    }
    return CG_BUFFER_ERROR;
  }

private:
  cg_status stage(uint32_t job, BufferPtr picture) {
    const auto status =
        ocria::readPage(picture, [&](const buffer::ImageMetadata &meta,
                                     const uint16_t *pixels) {
          ocria::stage_detector(pixels, meta.stride / sizeof(*pixels), job,
                                hw_->input);
          return CG_SUCCESS;
        });
    return status == CG_SUCCESS ? output_.post(kDo, job, std::move(picture))
                                : status;
  }

  buffer::Output output_;
  HardwareParams *const hw_;
};
