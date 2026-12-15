// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsAppParams.h"
#include "SdsSession.hpp"

template <typename OUT, int outputSamples>
class SdsSource : public GenericSource<OUT, outputSamples> {
public:
  SdsSource(FIFOBase<OUT> &out, const SdsSourceDirectSettings &params)
      : GenericSource<OUT, outputSamples>(out), stream_(params.stream),
        timing_(params.timing), sampleRate_(params.sampleRate),
        framesPerRecord_(params.framesPerRecord) {}

  template <class Settings,
            sds_node_detail::EnableSettings<Settings, SdsSourceSettings> = 0>
  SdsSource(FIFOBase<OUT> &out, const Settings &params)
      : GenericSource<OUT, outputSamples>(out), session_(params.hw_->sds),
        run_(params.run_), timing_(session_ ? &session_->timing() : nullptr),
        sampleRate_(params.sampleRate),
        framesPerRecord_(params.framesPerRecord) {}

  template <class Settings, sds_node_detail::EnableSettings<
                                Settings, SdsSourceRecordedSettings> = 0>
  SdsSource(FIFOBase<OUT> &out, const Settings &params)
      : GenericSource<OUT, outputSamples>(out), session_(params.hw_->sds),
        run_(params.run_), timing_(session_ ? &session_->timing() : nullptr),
        maxGapMs_(params.maxGapMs), readTimeoutMs_(params.readTimeoutMs),
        writeTimeoutMs_(params.writeTimeoutMs) {}

  cg_status init() override {
    if (!(session_ ? session_->hasPlayback() && run_ : stream_ != nullptr) ||
        !timing_) {
      return CG_INIT_FAILURE;
    }
    if (maxGapMs_) {
      const auto read = ticksForMs(readTimeoutMs_);
      const auto write = ticksForMs(writeTimeoutMs_);
      const auto gap = ticksForMs(maxGapMs_);
      if (!read || read > INT32_MAX || !write || write > INT32_MAX || !gap ||
          gap > INT32_MAX) {
        return CG_INIT_FAILURE;
      }
      readTimeoutTicks_ = static_cast<uint32_t>(read);
      periodTicks_ = static_cast<uint32_t>(write);
      *timing_ = {};
      return CG_SUCCESS;
    }
    if (!sampleRate_ || !framesPerRecord_ ||
        outputSamples % framesPerRecord_ != 0) {
      return CG_INIT_FAILURE;
    }
    const uint64_t ticks = uint64_t{framesPerRecord_} * osKernelGetTickFreq();
    const uint64_t milliseconds = uint64_t{framesPerRecord_} * 1000;
    const uint64_t periodTicks = ticks / sampleRate_;
    if (!periodTicks || periodTicks > INT32_MAX || ticks % sampleRate_ ||
        milliseconds % sampleRate_ || milliseconds / sampleRate_ > UINT32_MAX) {
      return CG_INIT_FAILURE;
    }
    periodTicks_ = static_cast<uint32_t>(periodTicks);
    periodMs_ = static_cast<uint32_t>(milliseconds / sampleRate_);
    *timing_ = {};
    return CG_SUCCESS;
  }

  int run() override {
    // A synchronous source must publish a complete block on success.
    if (stopping())
      return CG_STOP_SCHEDULER;
    if (!(sdsFlags & SDS_FLAG_PLAYBACK)) {
      // A host mode change can arrive before the service parks the graph.
      return maxGapMs_ ? CG_STOP_SCHEDULER : CG_BUFFER_ERROR;
    }
    return playBlock();
  }

  // Bind a new recording after initialization, while the scheduler is stopped
  // or paused.
  void bindStream(sdsId_t stream) {
    stream_ = stream;
    lastStatus_ = SDS_OK;
    *timing_ = {};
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
    auto &timing = *timing_;
    timing.pacingTimerCounts = 0;
    const uint32_t deadline =
        maxGapMs_        ? osKernelGetTickCount() + readTimeoutTicks_
        : timing.started ? timing.nextReleaseTick
                         : osKernelGetTickCount() + periodTicks_;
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
      const auto status = sds_node_detail::waitToRetry(
          lastStatus_, SDS_NO_DATA, CG_BUFFER_UNDERFLOW, deadline);
      if (status != CG_SUCCESS)
        return status;
    }

    if (timing.started) {
      const auto intervalMs = timeslot - timing.timeslot;
      if (maxGapMs_) {
        const auto status = paceRecorded(intervalMs, timing);
        if (status != CG_SUCCESS)
          return status;
      } else {
        if (intervalMs != periodMs_)
          return CG_BUFFER_ERROR;
        if (sds_node_detail::ticksUntil(deadline) > 0) {
          const auto start = osKernelGetSysTimerCount();
          if (osDelayUntil(deadline) != osOK &&
              sds_node_detail::ticksUntil(deadline) > 0) {
            return CG_OS_ERROR;
          }
          timing.pacingTimerCounts = osKernelGetSysTimerCount() - start;
        }
      }
    }

    if (stopping())
      return CG_STOP_SCHEDULER;
    this->getWriteBuffer();
    timing.timeslot = timeslot;
    // Schedule the next release from this one so a delayed graph never emits a
    // burst.
    previousRelease_ = osKernelGetTickCount();
    timing.nextReleaseTick = previousRelease_ + periodTicks_;
    timing.started = true;
    return CG_SUCCESS;
  }

private:
  static uint64_t ticksForMs(uint32_t ms) {
    return (uint64_t{ms} * osKernelGetTickFreq() + 999) / 1000;
  }

  /** @brief Bound gaps between recordings and wake periodically for host stop.
   */
  cg_status paceRecorded(uint32_t intervalMs, SdsPlaybackTiming &timing) {
    const auto release =
        previousRelease_ +
        static_cast<uint32_t>(ticksForMs(std::min(intervalMs, maxGapMs_)));
    auto remaining = sds_node_detail::ticksUntil(release);
    if (remaining <= 0)
      return CG_SUCCESS;
    const auto start = osKernelGetSysTimerCount();
    do {
      if (stopping())
        return CG_STOP_SCHEDULER;
      if (osDelay(static_cast<uint32_t>(std::min<int32_t>(remaining, 10))) !=
          osOK)
        return CG_OS_ERROR;
      remaining = sds_node_detail::ticksUntil(release);
    } while (remaining > 0);
    timing.pacingTimerCounts = osKernelGetSysTimerCount() - start;
    return CG_SUCCESS;
  }

  static constexpr int32_t bytes_ =
      sds_node_detail::recordBytes<OUT, outputSamples>();
  SdsSession *const session_ = nullptr;
  StreamRunState *const run_ = nullptr;
  sdsId_t stream_ = nullptr;
  SdsPlaybackTiming *const timing_;
  const uint32_t sampleRate_ = 0;
  const uint32_t framesPerRecord_ = 0;
  const uint32_t maxGapMs_ = 0;
  const uint32_t readTimeoutMs_ = 0;
  const uint32_t writeTimeoutMs_ = 0;
  uint32_t periodTicks_ = 0;
  uint32_t periodMs_ = 0;
  int32_t lastStatus_ = SDS_OK;
  uint32_t readTimeoutTicks_ = 0;
  uint32_t previousRelease_ = 0;
};
