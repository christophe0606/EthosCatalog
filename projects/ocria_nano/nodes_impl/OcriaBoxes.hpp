// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "IdentifiedNode.hpp"
#include "OcriaEvents.hpp"
#include "app_params.h"

/** Stitch one mask per detector completion and publish boxes for a full page.
 */
class OcriaBoxes final : public StreamNode,
                         public ContextSwitch,
                         public ResettableStreamState {
public:
  OcriaBoxes(EventQueue *queue, const OcriaBoxesParams &params)
      : nextTile_(queue), lines_(queue), hw_(params.hw_),
        workspace_(static_cast<ocria::PageWorkspace *>(params.workspace)) {}

  cg_status init() final {
    if (!hw_ || !hw_->input || !workspace_)
      return CG_INIT_FAILURE;
    // The scheduler owns the backing storage. Its single in-flight page keeps
    // this list stable through display. The BufferPtr also checks exclusivity.
    UniquePtr<std::byte> storage(reinterpret_cast<std::byte *>(&boxes_),
                                 [](void *) {});
    payload_ = BufferPtr::create_with(sizeof(boxes_), std::move(storage));
    return payload_ ? CG_SUCCESS : CG_MEMORY_ALLOCATION_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      nextTile_.subscribe(dst, dstPort);
    else if (port == 1)
      lines_.subscribe(dst, dstPort);
  }

  void resetState() final {
    // The first complete sequence overwrites every cell that will be read.
    expectedJob_ = 0;
    sequence_ = 0;
    timeslot_ = 0;
  }

  int pause() final {
    resetState();
    return CG_SUCCESS;
  }

  int resume() final { return CG_SUCCESS; }

  cg_status processEvent(int port, Event &&event) final {
    cg_status status = CG_BUFFER_ERROR;
    if (port == 0 && event.event_id == kValue &&
        event.wellFormed<uint32_t, BufferPtr>())
      status = event.apply<uint32_t, BufferPtr>(&OcriaBoxes::collect, *this);
    if (status != CG_SUCCESS)
      resetState();
    return status;
  }

private:
  cg_status collect(uint32_t job, BufferPtr picture) {
    const bool fast = job == ocria::fast_job;
    if (job != expectedJob_ && !(fast && expectedJob_ == 0))
      return CG_BUFFER_ERROR;
    const auto imageStatus = ocria::readPage(
        picture, [&](const buffer::ImageMetadata &meta, const uint16_t *) {
          if (expectedJob_ != 0 &&
              (sequence_ != meta.sequence || timeslot_ != meta.timeslot))
            return CG_BUFFER_ERROR;
          sequence_ = meta.sequence;
          timeslot_ = meta.timeslot;
          return CG_SUCCESS;
        });
    if (imageStatus != CG_SUCCESS)
      return imageStatus;

    ocria::stage_mask(hw_->input, job, *workspace_);
    if (!fast && job + 1 < ocria::detail_jobs) {
      expectedJob_ = job + 1;
      return nextTile_.post(kDo, expectedJob_, std::move(picture));
    }

    resetState();
    const auto status =
        buffer::writeBuffer(payload_, [&](std::byte *, uint32_t) {
          ocria::page_boxes(*workspace_, fast, boxes_);
          return CG_SUCCESS;
        });
    return status == CG_SUCCESS
               ? lines_.post(kValue, std::move(picture), payload_)
               : status;
  }

  buffer::Output nextTile_;
  buffer::Output lines_;
  HardwareParams *const hw_;
  ocria::PageWorkspace *const workspace_;
  ocria::PageBoxes boxes_{};
  BufferPtr payload_;
  uint32_t expectedJob_ = 0;
  uint32_t sequence_ = 0;
  uint32_t timeslot_ = 0;
};
