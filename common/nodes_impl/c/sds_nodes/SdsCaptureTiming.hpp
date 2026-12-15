// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "cmsis_os2.h"
#include <cstdint>

namespace sds_timing {

/** @brief Timestamp captured audio without accumulating per-block rounding. */
class AudioCaptureClock {
public:
  explicit AudioCaptureClock(uint32_t sampleRate) : sampleRate_(sampleRate) {}
  bool valid() const { return sampleRate_ != 0; }
  void reset() { samples_ = 0; }

  uint32_t nextTimeslot(uint32_t samplesPerChannel) {
    const auto timeslot = static_cast<uint32_t>(samples_ * 1000 / sampleRate_);
    samples_ += samplesPerChannel;
    return timeslot;
  }

private:
  const uint32_t sampleRate_;
  uint64_t samples_ = 0;
};

/** @brief Track a recorder's own cadence, or forward the live source timeslot.
 */
class AudioRecordingClock {
public:
  explicit AudioRecordingClock(uint32_t periodMs = 0) : periodMs_(periodMs) {}
  bool hasOwnPeriod() const { return periodMs_ != 0; }

  uint32_t nextTimeslot(uint32_t recording, uint32_t sourceTimeslot) {
    if (!hasOwnPeriod())
      return sourceTimeslot;
    if (recording_ != recording) {
      recording_ = recording;
      timeslot_ = 0;
    }
    const auto current = timeslot_;
    // Dropped blocks still take one period of capture time.
    timeslot_ += periodMs_;
    return current;
  }

private:
  const uint32_t periodMs_;
  uint32_t recording_ = 0;
  uint32_t timeslot_ = 0;
};

/** @brief Rebase picture capture ticks onto the first frame of a run. */
class PictureCaptureClock {
public:
  void reset() { started_ = false; }

  uint32_t timeslot(uint32_t captureTick) {
    if (!started_) {
      firstTick_ = captureTick;
      started_ = true;
    }
    const auto elapsed = uint64_t{captureTick - firstTick_} * 1000;
    return static_cast<uint32_t>(elapsed / osKernelGetTickFreq());
  }

private:
  uint32_t firstTick_ = 0;
  bool started_ = false;
};

/** @brief Select source timestamps or restart a live clock for each recording.
 */
class PictureRecordingClock {
public:
  explicit PictureRecordingClock(bool preserveSourceTimeslot)
      : preserveSourceTimeslot_(preserveSourceTimeslot) {}

  uint32_t timeslot(bool live, uint32_t recording, uint32_t sourceTimeslot,
                    uint32_t captureTick) {
    if (!live || preserveSourceTimeslot_)
      return sourceTimeslot;
    if (recording_ != recording) {
      recording_ = recording;
      capture_.reset();
    }
    return capture_.timeslot(captureTick);
  }

private:
  const bool preserveSourceTimeslot_;
  uint32_t recording_ = 0;
  PictureCaptureClock capture_;
};

} // namespace sds_timing
