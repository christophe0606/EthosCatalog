// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "IdentifiedNode.hpp"
#include "OcriaEvents.hpp"
#include "app_params.h"
#include "ocria_latin_charset.hpp"

/** Retain one page and stage one crop per event. Decode scores before reuse. */
class OcriaLines final : public StreamNode,
                         public ContextSwitch,
                         public ResettableStreamState {
public:
  OcriaLines(EventQueue *queue, const OcriaLinesParams &params)
      : recognize_(queue), display_(queue), hw_(params.hw_),
        textPool_(static_cast<osMemoryPoolId_t>(params.textPool)) {}

  cg_status init() final {
    return hw_ && hw_->input && textPool_ &&
                   osMemoryPoolGetBlockSize(textPool_) >=
                       stream_buffer::blockBytes(OCRIA_TEXT_BYTES)
               ? CG_SUCCESS
               : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      recognize_.subscribe(dst, dstPort);
    else if (port == 1)
      display_.subscribe(dst, dstPort);
  }

  void resetState() final {
    picture_ = {};
    boxes_ = {};
    index_ = 0;
    count_ = 0;
    textBytes_ = 0;
  }

  int pause() final {
    resetState();
    return CG_SUCCESS;
  }

  int resume() final { return CG_SUCCESS; }

  cg_status processEvent(int port, Event &&event) final {
    cg_status status = CG_BUFFER_ERROR;
    if (event.event_id == kValue) {
      if (port == 0 && event.wellFormed<BufferPtr, BufferPtr>())
        status =
            event.apply<BufferPtr, BufferPtr>(&OcriaLines::startPage, *this);
      else if (port == 1 && event.wellFormed<uint32_t>())
        status = event.apply<uint32_t>(&OcriaLines::decode, *this);
    }
    if (status != CG_SUCCESS)
      resetState();
    return status;
  }

private:
  static constexpr size_t entryBytes_ = 4;
  static constexpr size_t lineBytes_ = entryBytes_ * ocria::token_steps;
  static_assert(OCRIA_TEXT_BYTES >= OCRIA_MAX_LINES * (lineBytes_ + 1));
  static_assert(std::size(ocria::model_data::latin_charset) ==
                ocria::token_classes - 1);
  static_assert(
      [] {
        for (const char *entry : ocria::model_data::latin_charset) {
          size_t bytes = 0;
          while (*entry++)
            if (++bytes > entryBytes_)
              return false;
          if (bytes == 0)
            return false;
        }
        return true;
      }(),
      "The pinned charset must fit the per-entry UTF-8 byte bound");

  cg_status startPage(BufferPtr picture, BufferPtr boxes) {
    if (picture_ || !picture)
      return CG_BUFFER_ERROR;
    const auto status =
        ocria::readBoxes(boxes, [&](const ocria::PageBoxes &page) {
          count_ = page.count;
          return CG_SUCCESS;
        });
    if (status != CG_SUCCESS)
      return status;
    picture_ = std::move(picture);
    boxes_ = std::move(boxes);
    return count_ ? stageCrop() : finishPage();
  }

  cg_status stageCrop() {
    ocria::TextBox box{};
    const auto boxStatus =
        ocria::readBoxes(boxes_, [&](const ocria::PageBoxes &page) {
          if (index_ >= page.count)
            return CG_BUFFER_ERROR;
          box = page.boxes[index_];
          return CG_SUCCESS;
        });
    if (boxStatus != CG_SUCCESS)
      return boxStatus;
    const auto status =
        ocria::readPage(picture_, [&](const buffer::ImageMetadata &meta,
                                      const uint16_t *pixels) {
          return ocria::stage_crop(pixels, meta.width, meta.height,
                                   meta.stride / sizeof(*pixels), box,
                                   hw_->input)
                     ? CG_SUCCESS
                     : CG_BUFFER_ERROR;
        });
    return status == CG_SUCCESS ? recognize_.post(kDo, index_) : status;
  }

  cg_status decode(uint32_t index) {
    if (!picture_ || index != index_ || index_ >= count_)
      return CG_BUFFER_ERROR;
    const size_t offset = textBytes_ + (textBytes_ != 0);
    char *const line = text_.data() + offset;
    size_t end = ocria::decode_line(
        hw_->input, ocria::model_data::latin_charset, line, lineBytes_ + 1);
    // Discard spaces predicted around the line and empty recognitions so a
    // false detection does not add a blank row to the recorded text.
    while (end && line[end - 1] == ' ')
      --end;
    size_t start = 0;
    while (start < end && line[start] == ' ')
      ++start;
    if (start < end) {
      if (textBytes_)
        text_[textBytes_] = '\n';
      if (start)
        std::memmove(line, line + start, end - start);
      textBytes_ = offset + end - start;
    }
    ++index_;
    return index_ == count_ ? finishPage() : stageCrop();
  }

  cg_status finishPage() {
    // SDS rejects zero bytes. Encode an empty page as a single LF.
    if (!textBytes_) {
      text_[0] = '\n';
      textBytes_ = 1;
    }
    auto text = stream_buffer::allocate(textPool_, textBytes_);
    if (!text)
      return CG_MEMORY_ALLOCATION_FAILURE;
    const auto status =
        buffer::writeBuffer(text, [&](std::byte *dst, uint32_t size) {
          if (size != textBytes_)
            return CG_BUFFER_ERROR;
          std::memcpy(dst, text_.data(), size);
          return CG_SUCCESS;
        });
    if (status != CG_SUCCESS)
      return status;

    auto picture = std::move(picture_);
    auto boxes = std::move(boxes_);
    resetState();
    return display_.post(kValue, std::move(picture), std::move(boxes),
                         std::move(text));
  }

  buffer::Output recognize_;
  buffer::Output display_;
  HardwareParams *const hw_;
  const osMemoryPoolId_t textPool_;
  BufferPtr picture_;
  BufferPtr boxes_;
  std::array<char, OCRIA_TEXT_BYTES + 1> text_{};
  uint32_t index_ = 0;
  uint32_t count_ = 0;
  uint32_t textBytes_ = 0;
};
