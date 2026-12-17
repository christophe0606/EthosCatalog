// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "IdentifiedNode.hpp"
#include "OcriaEvents.hpp"
#include "app_params.h"
#include "board_nodes.h"

#include "cmsis_os2.h"

/** Share the exact annotated page between the LCD and both SDS recorders. */
class OcriaDisplay final : public StreamNode,
                           public ContextSwitch,
                           public ResettableStreamState {
public:
  OcriaDisplay(EventQueue *queue, const OcriaDisplayParams &params)
      : image_(queue), text_(queue), hw_(params.hw_) {}

  cg_status init() final {
    return hw_ && hw_->stats && hw_->framebuffers[0] && hw_->framebuffers[1] &&
                   hw_->framebuffers[0] != hw_->framebuffers[1]
               ? CG_SUCCESS
               : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      image_.subscribe(dst, dstPort);
    else if (port == 1)
      text_.subscribe(dst, dstPort);
  }

  void resetState() final { pendingText_ = {}; }

  int pause() final {
    resetState();
    return CG_SUCCESS;
  }

  int resume() final { return CG_SUCCESS; }

  cg_status processEvent(int port, Event &&event) final {
    if (port == 1 && event.event_id == kDo && pendingText_)
      return text_.post(kValue, timeslot_, std::move(pendingText_));
    if (port != 0 || event.event_id != kValue ||
        !event.wellFormed<BufferPtr, BufferPtr, BufferPtr>())
      return CG_BUFFER_ERROR;
    return event.apply<BufferPtr, BufferPtr, BufferPtr>(&OcriaDisplay::present,
                                                        *this);
  }

private:
  cg_status present(BufferPtr picture, BufferPtr boxes, BufferPtr text) {
    if (!text || pendingText_)
      return CG_BUFFER_ERROR;
    ocria::PageBoxes page{};
    const auto boxStatus =
        ocria::readBoxes(boxes, [&](const ocria::PageBoxes &list) {
          page = list;
          return CG_SUCCESS;
        });
    if (boxStatus != CG_SUCCESS)
      return boxStatus;
    boxes = {};

    uint32_t timeslot = 0;
    const uint32_t start = osKernelGetSysTimerCount();
    const auto status = scanout(picture, page, timeslot);
    hw_->stats->displayTimerTicks =
        hw_->stats->displayTimerTicks +
        static_cast<uint32_t>(osKernelGetSysTimerCount() - start);
    if (status != CG_SUCCESS)
      return status;

    hw_->stats->presented = hw_->stats->presented + 1;
    hw_->stats->lastTimeslot = timeslot;
    hw_->stats->lastLineCount = page.count;
    timeslot_ = timeslot;
    pendingText_ = std::move(text);
    const auto queued = image_.post(
        kValue, static_cast<uint32_t>(IMAGE_FORMAT_RGB565), std::move(picture));
    if (queued != CG_SUCCESS)
      resetState();
    return queued;
  }

  /** Wait for ownership of the back buffer, draw, and wait for scanout. */
  cg_status scanout(BufferPtr &picture, const ocria::PageBoxes &page,
                    uint32_t &timeslot) {
    // After a release timeout a prior swap may still be pending. Check before
    // writing to the previously scanned buffer, including after a pattern
    // reset.
    if (lcd_wait_for_release() != 0)
      return CG_OS_ERROR;
    auto *back = hw_->framebuffers[backIndex_];
    const auto status = buffer::writeBuffer(picture, [&](std::byte *data,
                                                         uint32_t size) {
      buffer::ImageMetadata meta{};
      if (size < sizeof(meta))
        return CG_BUFFER_ERROR;
      std::memcpy(&meta, data, sizeof(meta));
      auto *pixels = reinterpret_cast<uint16_t *>(data + sizeof(meta));
      if (meta.width != OCRIA_PAGE_WIDTH || meta.height != OCRIA_PAGE_HEIGHT ||
          reinterpret_cast<uintptr_t>(pixels) % alignof(uint16_t) ||
          !buffer::isValidImage(meta, IMAGE_FORMAT_RGB565, size - sizeof(meta)))
        return CG_BUFFER_ERROR;
      timeslot = meta.timeslot;
      const size_t stride = meta.stride / sizeof(*pixels);
      ocria::draw_boxes(pixels, stride, page);
      ocria::rotate_page(back, pixels, stride);
      return CG_SUCCESS;
    });
    if (status != CG_SUCCESS)
      return status;

    if (lcd_submit_region(back, 0, 0, OCRIA_LCD_WIDTH, OCRIA_LCD_HEIGHT) != 0)
      return CG_OS_ERROR;
    // Submission changes which buffer is safe for the next draw once released.
    backIndex_ ^= 1;
    return lcd_wait_for_release() == 0 ? CG_SUCCESS : CG_OS_ERROR;
  }

  buffer::Output image_;
  buffer::Output text_;
  HardwareParams *const hw_;
  BufferPtr pendingText_;
  uint32_t timeslot_ = 0;
  // Hardware starts on framebuffer 0. Keep this index across pattern resets.
  unsigned backIndex_ = 1;
};
