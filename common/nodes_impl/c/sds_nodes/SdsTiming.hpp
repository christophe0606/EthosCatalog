// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "cg_enums.h"
#include "cmsis_os2.h"
#include "sds.h"
#include <cstdint>

namespace sds_timing {

/** @brief Round up so a release or timeout never occurs early. */
inline uint64_t ticksForMs(uint32_t ms) {
  return (uint64_t{ms} * osKernelGetTickFreq() + 999) / 1000;
}

/** @brief Deadline measured in RTOS ticks using half-range rollover arithmetic.
 */
class Deadline {
public:
  explicit Deadline(uint32_t tick) : tick_(tick) {}

  static Deadline after(uint32_t ticks) {
    return Deadline(osKernelGetTickCount() + ticks);
  }

  static bool supports(uint64_t ticks) { return ticks <= INT32_MAX; }
  static bool supportsInterval(uint64_t ticks) {
    return ticks && supports(ticks);
  }

  int32_t remaining() const {
    return static_cast<int32_t>(tick_ - osKernelGetTickCount());
  }

  cg_status retryRead(int32_t status) const {
    return retry(status, SDS_NO_DATA, CG_BUFFER_UNDERFLOW);
  }

  cg_status retryWrite(int32_t status) const {
    return retry(status, SDS_NO_SPACE, CG_BUFFER_OVERFLOW);
  }

  /** @brief Wait for a fixed-period release and measure the actual wait. */
  cg_status waitForRelease(uint32_t &timerCounts) const {
    if (remaining() <= 0)
      return CG_SUCCESS;
    const auto start = osKernelGetSysTimerCount();
    if (osDelayUntil(tick_) != osOK && remaining() > 0)
      return CG_OS_ERROR;
    timerCounts = osKernelGetSysTimerCount() - start;
    return CG_SUCCESS;
  }

private:
  cg_status retry(int32_t status, int32_t wouldBlock,
                  cg_status bufferError) const {
    // SDS can report a busy stream lock as SDS_ERROR. Poll once per tick
    // and allow an attempt at the deadline if the wait wakes on time.
    if (status != wouldBlock && status != SDS_ERROR)
      return CG_BUFFER_ERROR;
    const auto timeout = status == wouldBlock ? bufferError : CG_BUFFER_ERROR;
    if (remaining() <= 0)
      return timeout;
    if (osDelay(1) != osOK)
      return CG_OS_ERROR;
    return remaining() < 0 ? timeout : CG_SUCCESS;
  }

  uint32_t tick_;
};

/** @brief Wait for host-side flag propagation or polling in milliseconds. */
inline bool delayMs(uint32_t ms) {
  const auto ticks = ticksForMs(ms);
  return Deadline::supports(ticks) &&
         osDelay(static_cast<uint32_t>(ticks)) == osOK;
}

} // namespace sds_timing

/** @brief Timing shared by an audio source and its recorder on one graph
 * thread. */
struct SdsPlaybackTiming {
  uint32_t timeslot = 0;
  uint32_t nextReleaseTick = 0;
  uint32_t pacingTimerCounts = 0;
  bool started = false;

  sds_timing::Deadline writeDeadline() const {
    return sds_timing::Deadline(nextReleaseTick);
  }

  void setTimeslot(uint32_t value) {
    timeslot = value;
    started = true;
  }
};
