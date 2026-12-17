// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../../common/nodes_impl/c/sds_nodes/SdsEventSink.hpp"
#include "app_params.h"
#include "cmsis_os2.h"

/** Record timestamped OCR text through SDS and measure replay acceptance. */
class OcriaRecord final : public SdsEventSink {
public:
  OcriaRecord(EventQueue *queue, const SdsEventSinkSettings &params)
      : SdsEventSink(queue, params), hw_(params.hw_) {}

  cg_status init() final {
    return hw_->stats ? SdsEventSink::init() : CG_INIT_FAILURE;
  }

protected:
  cg_status writeEvent(Event &&event, sdsId_t stream, bool live) final {
    const uint32_t start = osKernelGetSysTimerCount();
    const auto status =
        SdsEventSink::writeEvent(std::move(event), stream, live);
    hw_->stats->recorderTimerTicks =
        hw_->stats->recorderTimerTicks +
        static_cast<uint32_t>(osKernelGetSysTimerCount() - start);
    // A replay success means SDS accepted the record, even if the graph parks
    // before the shared sink can send its acknowledgement.
    if (!live && status == CG_SUCCESS) {
      const uint32_t tick = osKernelGetTickCount();
      if (hw_->stats->completed == 0)
        hw_->stats->firstRecordTick = tick;
      hw_->stats->lastRecordTick = tick;
      hw_->stats->completed = hw_->stats->completed + 1;
    }
    return status;
  }

private:
  HardwareParams *const hw_;
};
