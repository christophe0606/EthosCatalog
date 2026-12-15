// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsAppParams.h"
#include "SdsSession.hpp"
#include <atomic>

template <typename IN, int inputSamples>
class SdsSink : public GenericSink<IN, inputSamples> {
public:
  SdsSink(FIFOBase<IN> &in, const SdsSinkDirectSettings &params)
      : GenericSink<IN, inputSamples>(in), stream_(params.stream),
        timing_(params.timing) {}

  template <class Settings,
            sds_node_detail::EnableSettings<Settings, SdsSinkSettings> = 0>
  SdsSink(FIFOBase<IN> &in, const Settings &params)
      : GenericSink<IN, inputSamples>(in), session_(params.hw_->sds),
        run_(params.run_), timing_(session_ ? &session_->timing() : nullptr),
        recorderIndex_(params.recorderIndex), periodMs_(params.periodMs) {}

  cg_status init() final {
    if (!session_)
      return stream_ && timing_ ? CG_SUCCESS : CG_INIT_FAILURE;
    if (!run_ || !session_->hasRecorder(recorderIndex_))
      return CG_INIT_FAILURE;
    return session_->hasPlayback() || periodMs_ ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  int run() final {
    if (session_ && !session_->playingBack())
      return recordLiveBlock();
    if (!recordingEnabled_.load(std::memory_order_relaxed) ||
        (session_ && !session_->recorderSelected(recorderIndex_))) {
      // The scheduler still expects this firing to consume one input block.
      this->getReadBuffer();
      lastStatus_ = SDS_OK;
      return CG_SUCCESS;
    }
    const auto stream =
        session_ ? session_->recorderStream(recorderIndex_) : stream_;
    if (!stream)
      return CG_BUFFER_ERROR;
    const auto &timing = *timing_;
    if (!timing.started)
      return CG_BUFFER_ERROR;

    // Keep this block queued until SDS has accepted the entire record.
    const IN *in = this->getReadBuffer(0);
    for (;;) {
      if (run_ && run_->stopRequested.load())
        return CG_STOP_SCHEDULER;
      lastStatus_ = sdsWrite(stream, timing.timeslot, in, bytes_);
      if (lastStatus_ == bytes_)
        break;
      const auto status = sds_node_detail::waitToRetry(
          lastStatus_, SDS_NO_SPACE, CG_BUFFER_OVERFLOW,
          timing.nextReleaseTick);
      if (status != CG_SUCCESS)
        return status;
    }
    this->getReadBuffer();
    return CG_SUCCESS;
  }

  // The caller binds a new handle while the scheduler is stopped or paused.
  void bindStream(sdsId_t stream) {
    stream_ = stream;
    lastStatus_ = SDS_OK;
  }

  /** @brief Control subsequent writes without changing the stream or session
   * state. */
  void setRecordingEnabled(bool enabled) {
    recordingEnabled_.store(enabled, std::memory_order_relaxed);
  }

  int32_t lastSdsStatus() const { return lastStatus_; }

private:
  /** @brief Always drain the FIFO so live dataflow can continue across host
   * stop. */
  int recordLiveBlock() {
    const IN *in = this->getReadBuffer();
    const auto write = session_->recordingWrite(recorderIndex_);
    if (!write.stream) {
      lastStatus_ = SDS_OK;
      return CG_SUCCESS;
    }
    if (recordingSequence_ != session_->recordingSequence()) {
      recordingSequence_ = session_->recordingSequence();
      recordTimeslot_ = 0;
    }
    // A disabled sink or a busy SDS ring still takes one block of capture time.
    const auto timeslot =
        periodMs_ ? recordTimeslot_ : session_->timing().timeslot;
    lastStatus_ = recordingEnabled_.load(std::memory_order_relaxed)
                      ? sdsWrite(write.stream, timeslot, in, bytes_)
                      : SDS_OK;
    recordTimeslot_ += periodMs_;
    return CG_SUCCESS;
  }

  static constexpr int32_t bytes_ =
      sds_node_detail::recordBytes<IN, inputSamples>();
  SdsSession *const session_ = nullptr;
  StreamRunState *const run_ = nullptr;
  sdsId_t stream_ = nullptr;
  const SdsPlaybackTiming *const timing_;
  const size_t recorderIndex_ = 0;
  const uint32_t periodMs_ = 0;
  uint32_t recordTimeslot_ = 0;
  uint32_t recordingSequence_ = 0;
  int32_t lastStatus_ = SDS_OK;
  std::atomic<bool> recordingEnabled_{true};
};
