// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "EventQueue.hpp"
#include "NodeSupport.hpp"
#include "SdsAppParams.h"
#include "SdsSession.hpp"
#include "StreamBufferPool.hpp"
#include <atomic>

/** @brief Write each event's timestamp and opaque buffer as one SDS record. */
class SdsEventSink : public StreamNode {
public:
  template <class Settings,
            sds_node_detail::EnableSettings<Settings, SdsEventSinkSettings> = 0>
  explicit SdsEventSink(const Settings &params)
      : SdsEventSink(nullptr, params) {}
  explicit SdsEventSink(const SdsEventSinkDirectSettings &params)
      : SdsEventSink(nullptr, params) {}

  template <class Settings,
            sds_node_detail::EnableSettings<Settings, SdsEventSinkSettings> = 0>
  SdsEventSink(EventQueue *queue, const Settings &params)
      : recordBytes_(params.recordBytes), session_(params.hw_->sds),
        recorderIndex_(params.recorderIndex),
        timeoutTicks_(params.timeoutTicks), queue_(queue), blockDone_(queue) {}

  SdsEventSink(EventQueue *queue, const SdsEventSinkDirectSettings &params)
      : recordBytes_(params.recordBytes), stream_(params.stream),
        timeoutTicks_(params.timeoutTicks), queue_(queue), blockDone_(queue) {}

  cg_status init() override {
    if (recordBytes_ > INT32_MAX)
      return CG_INIT_FAILURE;
    if (session_) {
      if (!session_->hasRecorder(recorderIndex_))
        return CG_INIT_FAILURE;
      if (!session_->hasPlayback())
        return CG_SUCCESS;
      return timeoutTicks_ <= INT32_MAX ? CG_SUCCESS : CG_INIT_FAILURE;
    }
    return stream_ && timeoutTicks_ <= INT32_MAX ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (queue_ && port == 0)
      blockDone_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0)
      return CG_BUFFER_ERROR;
    const auto status = record(std::move(event));
    // The payload is released before asking a producer to acquire another
    // block.
    if (status != CG_SUCCESS || !queue_ || queue_->mustPause())
      return status;
    Event done(kDo, kNormalPriority);
    if (!done)
      return CG_MEMORY_ALLOCATION_FAILURE;
    return blockDone_.sendAsync(std::move(done)) || queue_->mustPause()
               ? CG_SUCCESS
               : CG_EVENT_QUEUE_FULL;
  }

  /** @brief Control subsequent writes without changing the stream or session
   * state. */
  void setRecordingEnabled(bool enabled) {
    recordingEnabled_.store(enabled, std::memory_order_relaxed);
  }

  int32_t lastSdsStatus() const { return lastStatus_; }

protected:
  /** @brief Decode a timestamped buffer. Adapters can supply a timestamp and
   * payload slice. */
  virtual cg_status writeEvent(Event &&event, sdsId_t stream, bool live) {
    if (!event.wellFormed<uint32_t, BufferPtr>())
      return CG_BUFFER_ERROR;
    return event.apply<uint32_t, BufferPtr>(
        [&](uint32_t timeslot, BufferPtr payload) {
          return stream_buffer::read(
              payload, [&](const std::byte *data, uint32_t size) {
                return writeRecord(stream, live, timeslot, data, size);
              });
        });
  }

  /** @brief Write an opaque payload whose buffer stays locked for this call. */
  cg_status writeRecord(sdsId_t stream, bool live, uint32_t timeslot,
                        const std::byte *data, uint32_t size) {
    if (!size || size > INT32_MAX || (recordBytes_ && size != recordBytes_))
      return CG_BUFFER_ERROR;
    if (live) {
      // Backpressure may drop a live record so capture can continue.
      lastStatus_ = sdsWrite(stream, timeslot, data, size);
      return CG_SUCCESS;
    }
    const auto deadline = osKernelGetTickCount() + timeoutTicks_;
    for (;;) {
      lastStatus_ = sdsWrite(stream, timeslot, data, size);
      if (lastStatus_ == static_cast<int32_t>(size))
        return CG_SUCCESS;
      const auto status = sds_node_detail::waitToRetry(
          lastStatus_, SDS_NO_SPACE, CG_BUFFER_OVERFLOW, deadline);
      if (status != CG_SUCCESS)
        return status;
    }
  }

  const uint32_t recordBytes_;
  SdsSession *const session_ = nullptr;

private:
  cg_status record(Event event) {
    if (!recordingEnabled_.load(std::memory_order_relaxed)) {
      lastStatus_ = SDS_OK;
      return CG_SUCCESS;
    }
    if (!session_) {
      return stream_ ? writeEvent(std::move(event), stream_, false)
                     : CG_BUFFER_ERROR;
    }
    auto &session = *session_;
    if (!session.playingBack()) {
      const auto write = session.recordingWrite(recorderIndex_);
      if (write.stream)
        return writeEvent(std::move(event), write.stream, true);
    } else if (session.recorderSelected(recorderIndex_)) {
      const auto stream = session.recorderStream(recorderIndex_);
      return stream ? writeEvent(std::move(event), stream, false)
                    : CG_BUFFER_ERROR;
    }
    lastStatus_ = SDS_OK;
    return CG_SUCCESS;
  }

  const sdsId_t stream_ = nullptr;
  const size_t recorderIndex_ = 0;
  const uint32_t timeoutTicks_;
  EventQueue *const queue_;
  EventOutput blockDone_;
  int32_t lastStatus_ = SDS_OK;
  std::atomic<bool> recordingEnabled_{true};
};
