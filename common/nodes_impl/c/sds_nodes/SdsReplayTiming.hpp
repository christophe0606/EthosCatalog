// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsAppParams.h"
#include "SdsTiming.hpp"
#include <algorithm>

namespace sds_timing {

/** @brief Schedule recorded gaps relative to the last actual release. */
class RecordedPacer {
public:
  void releasedAt(uint32_t tick) { lastReleaseTick_ = tick; }

  /** @brief Bound the gap and poll for cancellation in short waits. */
  template <typename StopRequested>
  cg_status wait(uint32_t intervalMs, uint32_t maxGapMs, StopRequested stopping,
                 uint32_t *timerCounts = nullptr) const {
    const auto gapTicks =
        static_cast<uint32_t>(ticksForMs(std::min(intervalMs, maxGapMs)));
    const Deadline release(lastReleaseTick_ + gapTicks);
    auto remaining = release.remaining();
    if (remaining <= 0)
      return CG_SUCCESS;

    const auto start = timerCounts ? osKernelGetSysTimerCount() : 0;
    do {
      if (stopping())
        return CG_STOP_SCHEDULER;
      if (osDelay(static_cast<uint32_t>(std::min<int32_t>(remaining, 10))) !=
          osOK)
        return CG_OS_ERROR;
      remaining = release.remaining();
    } while (remaining > 0);
    if (timerCounts)
      *timerCounts = osKernelGetSysTimerCount() - start;
    return CG_SUCCESS;
  }

private:
  uint32_t lastReleaseTick_ = 0;
};

/** @brief Validate, pace, and publish the timing of synchronous audio records.
 */
class AudioReplayClock {
public:
  AudioReplayClock(SdsPlaybackTiming *shared, SdsAudioPeriod fixed)
      : shared_(shared), fixed_(fixed) {}
  AudioReplayClock(SdsPlaybackTiming *shared, SdsRecordedAudioTiming recorded)
      : shared_(shared), recorded_(recorded) {}

  bool init(uint32_t blockSamples) {
    if (!shared_ ||
        !(usesRecordedTimeslots() ? initRecorded() : initFixed(blockSamples)))
      return false;
    reset();
    return true;
  }

  bool usesRecordedTimeslots() const { return recorded_.maxGapMs != 0; }

  /** @brief Start a fresh recording while the scheduler is parked. */
  void reset() { *shared_ = {}; }

  Deadline beginRead() {
    shared_->pacingTimerCounts = 0;
    if (usesRecordedTimeslots())
      return Deadline::after(readTimeoutTicks_);
    return shared_->started ? shared_->writeDeadline()
                            : Deadline::after(writeWindowTicks_);
  }

  template <typename StopRequested>
  cg_status waitForRelease(uint32_t timeslot, Deadline readDeadline,
                           StopRequested stopping) {
    if (!shared_->started)
      return CG_SUCCESS;
    const auto delta = timeslot - shared_->timeslot;
    if (usesRecordedTimeslots())
      return pacer_.wait(delta, recorded_.maxGapMs, stopping,
                         &shared_->pacingTimerCounts);
    return delta == periodMs_
               ? readDeadline.waitForRelease(shared_->pacingTimerCounts)
               : CG_BUFFER_ERROR;
  }

  /** @brief Expose the committed timeslot and its recorder deadline. */
  void release(uint32_t timeslot) {
    const auto tick = osKernelGetTickCount();
    pacer_.releasedAt(tick);
    shared_->nextReleaseTick = tick + writeWindowTicks_;
    shared_->setTimeslot(timeslot);
  }

private:
  bool initRecorded() {
    const auto read = ticksForMs(recorded_.readTimeoutMs);
    const auto write = ticksForMs(recorded_.writeTimeoutMs);
    const auto gap = ticksForMs(recorded_.maxGapMs);
    if (!Deadline::supportsInterval(read) ||
        !Deadline::supportsInterval(write) || !Deadline::supportsInterval(gap))
      return false;
    readTimeoutTicks_ = static_cast<uint32_t>(read);
    writeWindowTicks_ = static_cast<uint32_t>(write);
    return true;
  }

  bool initFixed(uint32_t blockSamples) {
    const auto [rate, frames] = fixed_;
    if (!rate || !frames || blockSamples % frames != 0)
      return false;
    const uint64_t ticks = uint64_t{frames} * osKernelGetTickFreq();
    const uint64_t milliseconds = uint64_t{frames} * 1000;
    const uint64_t periodTicks = ticks / rate;
    if (!Deadline::supportsInterval(periodTicks) || ticks % rate ||
        milliseconds % rate || milliseconds / rate > UINT32_MAX)
      return false;
    writeWindowTicks_ = static_cast<uint32_t>(periodTicks);
    periodMs_ = static_cast<uint32_t>(milliseconds / rate);
    return true;
  }

  SdsPlaybackTiming *const shared_;
  const SdsAudioPeriod fixed_{};
  const SdsRecordedAudioTiming recorded_{};
  uint32_t readTimeoutTicks_ = 0;
  uint32_t writeWindowTicks_ = 0;
  uint32_t periodMs_ = 0;
  RecordedPacer pacer_;
};

/** @brief Time sampled at the start of a picture read, before retry or pacing.
 */
struct CaptureStamp {
  uint32_t tick = 0;
  uint32_t timerCount = 0;
};

/** @brief Track timestamps and deadlines for pictures requested by events. */
class PictureReplayClock {
public:
  /** @param config Picture replay settings that outlive the clock. */
  explicit PictureReplayClock(const SdsPictureReplayTiming &config)
      : config_(config) {}

  bool valid() const {
    return Deadline::supports(config_.timeoutTicks) &&
           config_.framesPerSecond <= 1000 &&
           (!config_.maxGapMs ||
            Deadline::supportsInterval(ticksForMs(config_.maxGapMs)));
  }

  struct Read {
    CaptureStamp capture;
    Deadline deadline;
  };

  Read beginRead() const {
    const CaptureStamp capture{osKernelGetTickCount(),
                               osKernelGetSysTimerCount()};
    return {capture, Deadline(capture.tick + config_.timeoutTicks)};
  }

  void reset() { started_ = false; }

  /** @brief Validate a requested frame or wait for its recorded release. */
  template <typename StopRequested>
  cg_status accept(uint32_t timeslot, bool advanceOnGap,
                   StopRequested stopping) {
    const auto delta = timeslot - lastTimeslot_;
    if (config_.maxGapMs) {
      // Repeated timeslots release immediately. Backward jumps reach the cap.
      const auto status = started_
                              ? pacer_.wait(delta, config_.maxGapMs, stopping)
                              : CG_SUCCESS;
      if (status == CG_SUCCESS) {
        pacer_.releasedAt(osKernelGetTickCount());
        remember(timeslot);
      }
      return status == CG_STOP_SCHEDULER || stopping() ? CG_STOP_SCHEDULER
                                                       : status;
    }

    const auto status = started_ ? checkInterval(delta) : CG_SUCCESS;
    if (status == CG_SUCCESS || (status == CG_BUFFER_OVERFLOW && advanceOnGap))
      remember(timeslot);
    return status;
  }

private:
  cg_status checkInterval(uint32_t delta) const {
    const auto fps = config_.framesPerSecond;
    if (!delta || delta > INT32_MAX || (fps && delta < 1000 / fps))
      return CG_BUFFER_ERROR;
    if (fps && delta > (1000 + fps - 1) / fps)
      return CG_BUFFER_OVERFLOW;
    return CG_SUCCESS;
  }

  void remember(uint32_t timeslot) {
    lastTimeslot_ = timeslot;
    started_ = true;
  }

  const SdsPictureReplayTiming &config_;
  RecordedPacer pacer_;
  uint32_t lastTimeslot_ = 0;
  bool started_ = false;
};

} // namespace sds_timing
