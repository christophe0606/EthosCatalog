// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AudioFrameEvent.hpp"
#include "BufferEvent.hpp"
#include "IdentifiedNode.hpp"

/** @brief Forward the validated Q14 buffer unchanged to the output branches. */
class AudioIdentity final : public StreamNode,
                            public ContextSwitch,
                            public ResettableStreamState {
public:
  AudioIdentity(EventQueue *queue, const AudioIdentityParams &params)
      : recordBytes_(params.recordBytes), output_(queue) {}

  cg_status init() final {
    return recordBytes_ == sds_audio::frameBytes ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      output_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    return sds_audio::receiveFrame(
        port, std::move(event), [&](uint32_t timeslot, BufferPtr buffer) {
          const auto status = sds_audio::checkFrame(buffer, recordBytes_);
          return status == CG_SUCCESS
                     ? output_.post(kValue, timeslot, std::move(buffer))
                     : status;
        });
  }

  // Each event carries the complete state needed by the postprocessor.
  void resetState() final {}
  int pause() final { return CG_SUCCESS; }
  int resume() final { return CG_SUCCESS; }

private:
  const uint32_t recordBytes_;
  buffer::Output output_;
};
