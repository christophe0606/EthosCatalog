// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AudioFrameEvent.hpp"

/** @brief Present pre-rendered playback status pages at lifecycle transitions.
 */
class PlaybackLCD final : public StreamNode, public ContextSwitch {
public:
  PlaybackLCD(const PlaybackLCDParams &params)
      : stopped_(params.stoppedFrame), running_(params.runningFrame) {}

  cg_status init() final;
  int pause() final;
  int resume() final;

  /** @brief Fill both board-owned RGB565 pages before LCD initialization. */
  static void prepareFrames(uint16_t *stopped, uint16_t *running);

  cg_status processEvent(int port, Event &&event) final {
    // Data events share the recorder's buffer. Release our reference before
    // dispatch returns, without touching either displayed page.
    return sds_audio::receiveFrame(
        port, std::move(event), [](uint32_t, BufferPtr buffer) {
          return sds_audio::checkFrame(buffer, sds_audio::frameBytes);
        });
  }

private:
  uint16_t *const stopped_;
  uint16_t *const running_;
};
