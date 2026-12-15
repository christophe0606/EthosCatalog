// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/** @file
 *  @brief C settings types for SDS node instances stored in AppParams.
 *
 *  The graph generator supplies defaults. Firmware startup attaches runtime
 *  resources such as SDS sessions, open stream handles, and memory pools.
 *  The graph's run-state setter populates `run_` in the settings that use
 *  shared cancellation or report end of input.
 */
#pragma once

#include "hardware_params.h"
#include <stddef.h>
#include <stdint.h>

struct SdsPlaybackTiming;
struct StreamRunState;

/** @brief Sample rate in Hz and frame count per fixed-size audio record. */
typedef struct {
  uint32_t sampleRate;
  uint32_t framesPerRecord;
} SdsAudioPeriod;

/** @brief Gap cap and read and write timeout windows, in milliseconds. */
typedef struct {
  uint32_t maxGapMs;
  uint32_t readTimeoutMs;
  uint32_t writeTimeoutMs;
} SdsRecordedAudioTiming;

/** @brief Picture read timeout, optional rate check, and optional gap cap. */
typedef struct {
  uint32_t timeoutTicks;     /**< Zero makes one read attempt. */
  uint32_t framesPerSecond;  /**< Zero disables the fixed-rate check. */
  uint32_t maxGapMs;         /**< Zero leaves pacing to the request clock. */
} SdsPictureReplayTiming;

/** @brief Picture write timeout and live timestamp policy. */
typedef struct {
  uint32_t timeoutTicks;           /**< Zero makes one write attempt. */
  uint32_t preserveSourceTimeslot; /**< Nonzero keeps live source timestamps. */
} SdsPictureRecordTiming;

/** @brief Configure a session-backed SdsSource with a fixed interval between
 * records.
 *
 *  The interval is derived from the sample rate and the number of frames
 *  per record. The source reads cancellation and reports end of input
 *  through the shared run state.
 */
typedef struct {
  HardwareParams *hw_;
  struct StreamRunState *run_;
  SdsAudioPeriod playback;
} SdsSourceSettings;

/** @brief Configure a session-backed SdsSource paced by recorded timeslots.
 *
 *  Use this layout when the graph sets `max_gap_ms`. The gap cap limits the
 *  delay between records. The timeouts bound source reads and downstream
 *  recorder writes. The shared run state allows cancellation during pacing
 *  and records end of input.
 */
typedef struct {
  HardwareParams *hw_;
  struct StreamRunState *run_;
  SdsRecordedAudioTiming playback;
} SdsSourceRecordedSettings;

/** @brief Configure a fixed-period SdsSource with an application-opened stream.
 *
 *  Share the timing object with any direct SdsSink that records data derived
 *  from this source.
 */
typedef struct {
  SdsAudioPeriod playback;
  void *stream;
  struct SdsPlaybackTiming *timing;
} SdsSourceDirectSettings;

/** @brief Configure a dataflow SdsSink that writes to a recorder in its
 * session.
 *
 *  The recorder index selects the output endpoint. For live recording,
 *  `periodMs` advances the timeslot per record. A zero period uses the
 *  session's source timeslot. The shared run state can cancel a replay write.
 */
typedef struct {
  HardwareParams *hw_;
  struct StreamRunState *run_;
  size_t recorderIndex;
  uint32_t periodMs;
} SdsSinkSettings;

/** @brief Configure a dataflow SdsSink with an application-opened output
 * stream.
 *
 *  The upstream source supplies the shared timeslot and write deadline.
 */
typedef struct {
  void *stream;
  const struct SdsPlaybackTiming *timing;
} SdsSinkDirectSettings;

/** @brief Configure a session-backed SdsPictureSource for picture replay.
 *
 *  The session supplies the input handle. These settings describe the image
 *  payload, buffer pool, pacing, and error handling. The source checks the
 *  shared run state for cancellation during reads and pacing.
 */
typedef struct {
  HardwareParams *hw_;
  struct StreamRunState *run_;
  uint32_t pictureBytes;
  SdsPictureReplayTiming playback;
  uint32_t overflowPolicy;
  uint32_t statusHandlesErrors;
  uint32_t format;
  uint32_t width;
  uint32_t height;
  void *pool;
} SdsPictureSourceSettings;

/** @brief Configure SDSCamera to switch between live capture and picture
 * replay.
 *
 *  Reuses the picture source layout. Hardware supplies the camera and SDS
 *  session. Live and recorded frames must have matching image layouts.
 */
typedef SdsPictureSourceSettings SDSCameraSettings;

/** @brief Configure SdsPictureSource with an application-managed input stream.
 *
 *  Use `stream` for a fixed handle or `streamHandle` for a slot that the
 *  application updates between runs while workers are parked.
 */
typedef struct {
  uint32_t pictureBytes;
  SdsPictureReplayTiming playback;
  uint32_t overflowPolicy;
  uint32_t statusHandlesErrors;
  uint32_t format;
  uint32_t width;
  uint32_t height;
  void *pool;
  void *stream;
  void *const *streamHandle;
} SdsPictureSourceDirectSettings;

/** @brief Configure SdsPictureSink to record typed image pixels through a
 * session.
 *
 *  The format and byte count describe the expected payload. The recorder
 *  index selects the session endpoint, and `preserveSourceTimeslot` keeps
 *  live image timestamps for alignment with other streams.
 */
typedef struct {
  HardwareParams *hw_;
  uint32_t pictureBytes;
  SdsPictureRecordTiming recording;
  uint32_t format;
  size_t recorderIndex;
} SdsPictureSinkSettings;

/** @brief Configure SdsPictureSink to record typed image pixels to an open
 * stream.
 *
 *  The application supplies the handle. The format, byte count, and
 *  timestamp policy describe how to record incoming frames.
 */
typedef struct {
  uint32_t pictureBytes;
  SdsPictureRecordTiming recording;
  uint32_t format;
  void *stream;
} SdsPictureSinkDirectSettings;

/** @brief Configure SdsEventSink to record timestamped payloads through a
 * session.
 *
 *  The recorder index selects the destination. Set `recordBytes` to zero
 *  to use the size of each incoming payload.
 */
typedef struct {
  HardwareParams *hw_;
  uint32_t recordBytes;
  uint32_t timeoutTicks;
  size_t recorderIndex;
} SdsEventSinkSettings;

/** @brief Configure SdsEventSink to record timestamped payloads to an open
 * stream.
 *
 *  The application supplies the handle. A nonzero `recordBytes` enforces
 *  a fixed payload size.
 */
typedef struct {
  uint32_t recordBytes;
  uint32_t timeoutTicks;
  void *stream;
} SdsEventSinkDirectSettings;

/** @brief Configure SdsPicturePlaybackStop to mark picture EOF in the shared
 * run state. */
typedef struct {
  HardwareParams *hw_;
  struct StreamRunState *run_;
} SdsPicturePlaybackStopParams;

/** @brief Configure SDSMicrophone for live capture and timestamp-paced replay.
 *
 *  Hardware supplies the microphone and SDS session. The sample rate
 *  determines live capture timeslots, and the gap and timeout settings
 *  control replay.
 */
typedef struct {
  HardwareParams *hw_;
  struct StreamRunState *run_;
  uint32_t sampleRate;
  SdsRecordedAudioTiming playback;
} SDSMicrophoneSettings;
