// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "OcriaEvents.hpp"
#include "OcriaMethodRuntime.hpp"
#include "app_params.h"
#include "cmsis_os2.h"

/** Execute one stateless cached method. No planned-arena view enters an event.
 */
class OcriaMethod final : public StreamNode {
public:
  OcriaMethod(EventQueue *queue, const OcriaMethodParams &params)
      : output_(queue), hw_(params.hw_), method_(params.method) {}

  cg_status init() final {
    if (!hw_ || !hw_->module || !hw_->input || !hw_->stats)
      return CG_INIT_FAILURE;
    runtime_ = ocria::makeMethodRuntime(*hw_->module, hw_->input, method_);
    return runtime_ ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      output_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0 || event.event_id != kDo || !runtime_)
      return CG_BUFFER_ERROR;
    if (method_ == 0) {
      if (!event.wellFormed<uint32_t, BufferPtr>())
        return CG_BUFFER_ERROR;
      return event.apply<uint32_t, BufferPtr>(
          [&](uint32_t job, BufferPtr picture) {
            if (!picture || job > ocria::fast_job)
              return CG_BUFFER_ERROR;
            if (!invoke(hw_->stats->detected, hw_->stats->detectorTimerTicks))
              return CG_BUFFER_ERROR;
            return output_.post(kValue, job, std::move(picture));
          });
    }

    if (!event.wellFormed<uint32_t>())
      return CG_BUFFER_ERROR;
    return event.apply<uint32_t>([&](uint32_t index) {
      if (index >= OCRIA_MAX_LINES ||
          !invoke(hw_->stats->recognized, hw_->stats->recognizerTimerTicks))
        return CG_BUFFER_ERROR;
      return output_.post(kValue, index);
    });
  }

private:
  /** Include staged output and failed attempts in the method timing. */
  bool invoke(volatile uint32_t &attempts, volatile uint64_t &ticks) {
    attempts = attempts + 1;
    const uint32_t start = osKernelGetSysTimerCount();
    const bool success = ocria::executeMethod(*runtime_);
    ticks = ticks + static_cast<uint32_t>(osKernelGetSysTimerCount() - start);
    return success;
  }

  buffer::Output output_;
  HardwareParams *const hw_;
  const unsigned method_;
  ocria::MethodRuntimePtr runtime_;
};
