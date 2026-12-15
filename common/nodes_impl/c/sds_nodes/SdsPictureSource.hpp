// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "EventQueue.hpp"
#include "IdentifiedNode.hpp"
#include "NodeSupport.hpp"
#include "SdsPictureEndpoint.hpp"
#include "SdsReplayTiming.hpp"
#include "SdsSession.hpp"

class SdsPictureSource : public StreamNode, public ResettableStreamState {
public:
  enum Selector { picture, pictureEnd, pictureError, pictureDropped };
  static std::array<uint16_t, 4> selectors;

  template <class Settings, sds_node_detail::EnableSettings<
                                Settings, SdsPictureSourceSettings> = 0>
  SdsPictureSource(EventQueue *queue, const Settings &params)
      : SdsPictureSource(queue, params, selectors) {}

  SdsPictureSource(EventQueue *queue,
                   const SdsPictureSourceDirectSettings &params)
      : queue_(queue), pictures_(queue), status_(queue), params_(params),
        clock_(params_.playback), selectors_(selectors) {}

  cg_status init() override {
    if (!queue_ ||
        !(session_ ? session_->hasPlayback() && run_ : stream() != nullptr) ||
        !params_.pool || !params_.pictureBytes ||
        params_.pictureBytes > INT32_MAX || !clock_.valid() ||
        osMemoryPoolGetBlockSize(params_.pool) <
            sdsPicturePoolBlockBytes(params_.pictureBytes, pictureFormat()) ||
        (typed() &&
         !buffer::isValidImage(metadata(), pictureFormat(), params_.pictureBytes))) {
      return CG_INIT_FAILURE;
    }
    if (skipOnOverflow() && !discardPixels_) {
      if (osMemoryPoolGetCapacity(params_.pool) < 2)
        return CG_INIT_FAILURE;
      discardPixels_ = allocatePixels();
      if (!discardPixels_)
        return CG_MEMORY_ALLOCATION_FAILURE;
    }
    resetState();
    return CG_SUCCESS;
  }

  void resetState() override {
    clock_.reset();
    lastStatus_ = SDS_OK;
    sequence_ = 0;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      pictures_.subscribe(dst, dstPort);
    if (port == 1)
      status_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) override {
    lastStatus_ = SDS_OK;
    if (port != 0 || event.event_id != kDo)
      return reportError(CG_BUFFER_ERROR);
    const auto handle = stream();
    if (stopping())
      return CG_SUCCESS;
    if (!handle)
      return reportError(CG_BUFFER_ERROR);

    auto pixels = allocatePixels();
    const bool poolExhausted = !pixels;
    if (poolExhausted && !discardPixels_)
      return reportError(CG_MEMORY_ALLOCATION_FAILURE);
    auto *const storage = poolExhausted ? discardPixels_.get() : pixels.get();
    auto *const data = storage + (typed() ? sizeof(buffer::ImageMetadata) : 0);

    const auto read = clock_.beginRead();
    uint32_t timeslot = 0;
    for (;;) {
      if (stopping())
        return CG_SUCCESS;
      lastStatus_ = sdsRead(handle, &timeslot, data, params_.pictureBytes);
      if (lastStatus_ == static_cast<int32_t>(params_.pictureBytes))
        break;
      if (lastStatus_ == SDS_EOS) {
        if (status_.sendAsync(kNormalPriority, selectors_[pictureEnd]) ||
            stopping())
          return CG_SUCCESS;
        return reportError(CG_EVENT_QUEUE_FULL);
      }
      const auto status = read.deadline.retryRead(lastStatus_);
      if (status != CG_SUCCESS)
        return reportError(status);
    }

    const auto timing = clock_.accept(timeslot, skipOnOverflow(), [this] { return stopping(); });
    if (timing == CG_STOP_SCHEDULER)
      return CG_SUCCESS;
    if (timing != CG_SUCCESS) {
      return reportError(timing,
                         timing == CG_BUFFER_OVERFLOW && skipOnOverflow());
    }
    if (poolExhausted)
      return reportError(CG_MEMORY_ALLOCATION_FAILURE, true);

    if (typed()) {
      const auto meta = metadata(++sequence_, timeslot, read.capture);
      std::memcpy(storage, &meta, sizeof(meta));
    }
    const uint32_t bytes =
        params_.pictureBytes + (typed() ? sizeof(buffer::ImageMetadata) : 0);
    auto buffer = BufferPtr::create_with(bytes, std::move(pixels));
    return publishPicture(std::move(buffer), timeslot);
  }

  int32_t lastSdsStatus() const { return lastStatus_; }

protected:
  /** @brief Preserve the derived camera node's event selectors for picture
   * replay. */
  template <class Settings, sds_node_detail::EnableSettings<
                                Settings, SdsPictureSourceSettings> = 0>
  SdsPictureSource(EventQueue *queue, const Settings &params,
                   const std::array<uint16_t, 4> &eventSelectors)
      : queue_(queue), pictures_(queue), status_(queue),
        params_{params.pictureBytes,
                params.playback,
                params.overflowPolicy,
                params.statusHandlesErrors,
                params.format,
                params.width,
                params.height,
                params.pool,
                nullptr,
                nullptr},
        clock_(params_.playback), session_(params.hw_->sds), run_(params.run_),
        selectors_(eventSelectors) {}

  const SdsPictureSourceDirectSettings &pictureParams() const {
    return params_;
  }
  ImageFormat pictureFormat() const {
    return static_cast<ImageFormat>(params_.format);
  }

  /** @brief Request graceful finish in the run state shared with the scheduler.
   */
  void finishInput() { run_->finishRequested.store(true); }

  bool stopping() const {
    return queue_->mustPause() || (run_ && run_->stopRequested.load());
  }

  /** @brief Publish an image from either a replay buffer or a live camera
   * lease. */
  cg_status publishPicture(BufferPtr buffer, uint32_t timeslot) {
    if (!buffer)
      return reportError(CG_MEMORY_ALLOCATION_FAILURE);
    Event output(typed() ? kValue : selectors_[picture], kNormalPriority,
                 typed() ? params_.format : timeslot, std::move(buffer));
    if (!output)
      return reportError(CG_MEMORY_ALLOCATION_FAILURE);
    if (!pictures_.sendAsync(std::move(output)) && !stopping()) {
      return reportError(CG_EVENT_QUEUE_FULL, skipOnOverflow());
    }
    return CG_SUCCESS;
  }

  cg_status reportError(cg_status error, bool skipped = false) {
    const auto selector = selectors_[skipped ? pictureDropped : pictureError];
    const auto status = static_cast<int32_t>(error);
    // Direct delivery works when the picture queue is full and before a fatal
    // return pauses it.
    status_.sendSync(kHighPriority, selector, status);
    EventQueue::callSyncHandler(nodeID(),
                                Event(selector, kHighPriority, status));
    return skipped || params_.statusHandlesErrors ? CG_SUCCESS : error;
  }

private:
  sdsId_t stream() const {
    return session_               ? session_->playbackStream()
           : params_.streamHandle ? *params_.streamHandle
                                  : params_.stream;
  }
  bool skipOnOverflow() const {
    return params_.overflowPolicy ==
           static_cast<uint32_t>(SdsPictureOverflowPolicy::Skip);
  }
  bool typed() const { return params_.format != IMAGE_FORMAT_UNSPECIFIED; }
  buffer::ImageMetadata metadata(uint32_t sequence = 0, uint32_t timeslot = 0,
                                 sds_timing::CaptureStamp capture = {}) const {
    return {params_.width,
            params_.height,
            params_.width * buffer::bytesPerPixel(pictureFormat()),
            sequence,
            timeslot,
            capture.timerCount,
            capture.tick,
            0};
  }

  UniquePtr<std::byte> allocatePixels() const {
    return stream_buffer::lease(params_.pool);
  }

  EventQueue *const queue_;
  EventOutput pictures_;
  EventOutput status_;
  const SdsPictureSourceDirectSettings params_;
  sds_timing::PictureReplayClock clock_;
  SdsSession *const session_ = nullptr;
  StreamRunState *const run_ = nullptr;
  const std::array<uint16_t, 4> &selectors_;
  UniquePtr<std::byte> discardPixels_;
  uint32_t sequence_ = 0;
  int32_t lastStatus_ = SDS_OK;
};
