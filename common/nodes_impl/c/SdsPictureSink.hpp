// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsEventSink.hpp"
#include "SdsPictureEndpoint.hpp"

/** @brief Record the pixel payload of each typed image event. */
class SdsPictureSink : public SdsEventSink {
public:
    explicit SdsPictureSink(const SdsPictureSinkParams& params) : SdsPictureSink(nullptr, params) {}

    SdsPictureSink(EventQueue* queue, const SdsPictureSinkParams& params)
        : SdsEventSink(queue, {params.stream, params.pictureBytes, params.timeoutTicks,
                             params.session, params.recorderIndex}),
          format_(params.format), preserveSourceTimeslot_(params.preserveSourceTimeslot) {}

    cg_status init() final {
        if (!params_.recordBytes || !image::bytesPerPixel(format_)) return CG_INIT_FAILURE;
        return SdsEventSink::init();
    }

private:
    cg_status writeEvent(Event&& event, sdsId_t stream, bool live) final {
        return image::receive(std::move(event), format_, [&](BufferPtr frame) {
            return image::read(frame, format_, [&](const image::Metadata& meta, const std::byte* pixels) {
                const auto size = meta.stride * meta.height;
                if (size != params_.recordBytes) return CG_BUFFER_ERROR;
                const auto timeslot = live && !preserveSourceTimeslot_ ? captureTimeslot(meta) : meta.timeslot;
                return writeRecord(stream, live, timeslot, pixels, size);
            });
        });
    }

    /** @brief Measure elapsed capture time from the first image of this recording. */
    uint32_t captureTimeslot(const image::Metadata& meta) {
        const auto sequence = params_.session->recordingSequence();
        if (recordingSequence_ != sequence) {
            recordingSequence_ = sequence;
            firstCaptureTick_ = meta.captureTick;
        }
        const auto elapsed = uint64_t{meta.captureTick - firstCaptureTick_} * 1000;
        return static_cast<uint32_t>(elapsed / osKernelGetTickFreq());
    }

    const ImageFormat format_;
    const bool preserveSourceTimeslot_;
    uint32_t recordingSequence_ = 0;
    uint32_t firstCaptureTick_ = 0;
};
