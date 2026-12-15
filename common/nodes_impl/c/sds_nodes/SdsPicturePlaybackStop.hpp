// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsPictureSource.hpp"
#include "SdsSession.hpp"

/** @brief Notify the run service when the picture source exhausts the current
 * SDS pattern. */
class SdsPicturePlaybackStop : public StreamNode {
public:
  explicit SdsPicturePlaybackStop(const SdsPicturePlaybackStopParams &params)
      : session_(params.hw_->sds), run_(params.run_) {}

  cg_status init() final {
    return session_ && session_->hasPlayback() && run_ ? CG_SUCCESS
                                                       : CG_INIT_FAILURE;
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0)
      return CG_BUFFER_ERROR;
    const auto &selectors = SdsPictureSource::selectors;
    if (event.event_id == selectors[SdsPictureSource::pictureEnd]) {
      run_->endOfInput = true;
      return EventQueue::callSyncHandler(nodeID(),
                                         Event(kStopGraph, kNormalPriority))
                 ? CG_SUCCESS
                 : CG_BUFFER_ERROR;
    }
    // The source reports errors to the runtime and drops to any other status
    // subscribers.
    return (event.event_id == selectors[SdsPictureSource::pictureError] ||
            event.event_id == selectors[SdsPictureSource::pictureDropped]) &&
                   event.wellFormed<int32_t>()
               ? CG_SUCCESS
               : CG_BUFFER_ERROR;
  }

private:
  SdsSession *const session_;
  StreamRunState *const run_;
};
