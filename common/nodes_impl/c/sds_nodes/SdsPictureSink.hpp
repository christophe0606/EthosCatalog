// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsCaptureTiming.hpp"
#include "SdsEventSink.hpp"
#include "SdsPictureEndpoint.hpp"

/** @brief Record the pixel payload of each typed image event. */
class SdsPictureSink : public SdsEventSink {
public:
  template <class Settings, sds_node_detail::EnableSettings<
                                Settings, SdsPictureSinkSettings> = 0>
  explicit SdsPictureSink(const Settings &params)
      : SdsPictureSink(nullptr, params) {}
  explicit SdsPictureSink(const SdsPictureSinkDirectSettings &params)
      : SdsPictureSink(nullptr, params) {}

  template <class Settings, sds_node_detail::EnableSettings<
                                Settings, SdsPictureSinkSettings> = 0>
  SdsPictureSink(EventQueue *queue, const Settings &params)
      : SdsEventSink(queue,
                     SdsEventSinkSettings{params.hw_, params.pictureBytes,
                                          params.recording.timeoutTicks,
                                          params.recorderIndex}),
        format_(static_cast<ImageFormat>(params.format)),
        clock_(params.recording.preserveSourceTimeslot != 0) {}

  SdsPictureSink(EventQueue *queue, const SdsPictureSinkDirectSettings &params)
      : SdsEventSink(queue, SdsEventSinkDirectSettings{params.pictureBytes,
                                                       params.recording.timeoutTicks,
                                                       params.stream}),
        format_(static_cast<ImageFormat>(params.format)),
        clock_(params.recording.preserveSourceTimeslot != 0) {}

  cg_status init() final {
    if (!recordBytes_ || !buffer::bytesPerPixel(format_))
      return CG_INIT_FAILURE;
    return SdsEventSink::init();
  }

private:
  cg_status writeEvent(Event &&event, sdsId_t stream, bool live) final {
    return buffer::receiveImage(std::move(event), format_, [&](BufferPtr frame) {
      return buffer::readImage(
          frame, format_,
          [&](const buffer::ImageMetadata &meta, const std::byte *pixels) {
            const auto size = meta.stride * meta.height;
            if (size != recordBytes_)
              return CG_BUFFER_ERROR;
            const auto recording = live ? session_->recordingSequence() : 0;
            const auto timeslot = clock_.timeslot(live, recording, meta.timeslot, meta.captureTick);
            return writeRecord(stream, live, timeslot, pixels, size);
          });
    });
  }

  const ImageFormat format_;
  sds_timing::PictureRecordingClock clock_;
};
