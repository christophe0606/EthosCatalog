// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

/** Progress visible to the debugger while an SDS playback pattern runs. */
typedef struct {
  uint32_t detected, recognized, presented, completed;
  uint32_t patternCount, lastTimeslot, lastLineCount;
  uint32_t fastMode, patternTicks;
  uint32_t firstRecordTick, lastRecordTick;
  uint64_t detectorTimerTicks, recognizerTimerTicks;
  uint64_t displayTimerTicks, recorderTimerTicks;
  uint32_t modelCrc;
  int32_t runResult, closeStatus;
} OcriaDemoStats;
