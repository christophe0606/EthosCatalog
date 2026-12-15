// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsReplayTiming.hpp"
#include "SdsSession.hpp"

template <typename OUT, int outputSamples>
class SdsSource : public GenericSource<OUT, outputSamples> {
public:
  SdsSource(FIFOBase<OUT> &out, const SdsSourceDirectSettings &params)
      : GenericSource<OUT, outputSamples>(out), stream_(params.stream),
        clock_(params.timing, params.playback) {}

  template <class Settings,
            sds_node_detail::EnableSettings<Settings, SdsSourceSettings> = 0>
  SdsSource(FIFOBase<OUT> &out, const Settings &params)
      : GenericSource<OUT, outputSamples>(out), session_(params.hw_->sds),
        run_(params.run_),
        clock_(session_ ? &session_->timing() : nullptr, params.playback) {}

  template <class Settings, sds_node_detail::EnableSettings<
                                Settings, SdsSourceRecordedSettings> = 0>
  SdsSource(FIFOBase<OUT> &out, const Settings &params)
      : GenericSource<OUT, outputSamples>(out), session_(params.hw_->sds),
        run_(params.run_),
        clock_(session_ ? &session_->timing() : nullptr, params.playback) {}

  cg_status init() override {
    const bool bound = session_ ? session_->hasPlayback() && run_ : stream_ != nullptr;
    return bound && clock_.init(outputSamples) ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  int run() override {
    // A synchronous source must publish a complete block on success.
    if (stopping())
      return CG_STOP_SCHEDULER;
    if (!(sdsFlags & SDS_FLAG_PLAYBACK)) {
      // A host mode change can arrive before the service parks the graph.
      return clock_.usesRecordedTimeslots() ? CG_STOP_SCHEDULER : CG_BUFFER_ERROR;
    }
    return playBlock();
  }

  // Bind a new recording after initialization, while the scheduler is stopped
  // or paused.
  void bindStream(sdsId_t stream) {
    stream_ = stream;
    lastStatus_ = SDS_OK;
    clock_.reset();
  }

  int32_t lastSdsStatus() const { return lastStatus_; }

protected:
  /** @brief Check the shared run state before borrowing or publishing a block.
   */
  bool stopping() const { return run_ && run_->stopRequested.load(); }

  /** @brief Read a block when the run service has already selected Playback. */
  int playBlock() {
    const auto stream = session_ ? session_->playbackStream() : stream_;
    if (!stream)
      return CG_BUFFER_ERROR;
    const auto deadline = clock_.beginRead();
    // Obtain the write address without publishing samples to the FIFO yet.
    OUT *out = this->getWriteBuffer(0);
    uint32_t timeslot = 0;
    for (;;) {
      if (stopping())
        return CG_STOP_SCHEDULER;
      lastStatus_ = sdsRead(stream, &timeslot, out, bytes_);
      if (lastStatus_ == bytes_)
        break;
      if (lastStatus_ == SDS_EOS) {
        if (run_)
          run_->endOfInput = true;
        return CG_STOP_SCHEDULER;
      }
      const auto status = deadline.retryRead(lastStatus_);
      if (status != CG_SUCCESS)
        return status;
    }

    const auto release = clock_.waitForRelease(timeslot, deadline, [this] { return stopping(); });
    if (release != CG_SUCCESS)
      return release;

    if (stopping())
      return CG_STOP_SCHEDULER;
    this->getWriteBuffer();
    clock_.release(timeslot);
    return CG_SUCCESS;
  }

private:
  static constexpr int32_t bytes_ =
      sds_node_detail::recordBytes<OUT, outputSamples>();
  SdsSession *const session_ = nullptr;
  StreamRunState *const run_ = nullptr;
  sdsId_t stream_ = nullptr;
  sds_timing::AudioReplayClock clock_;
  int32_t lastStatus_ = SDS_OK;
};
