// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsPictureEndpoint.hpp"
#include "SdsSession.hpp"

class SdsPictureSink : public StreamNode {
public:
    enum Selector { picture };
    static std::array<uint16_t, 1> selectors;

    explicit SdsPictureSink(const SdsPictureSinkParams& params) : params_(params) {}

    cg_status init() final {
        if (!params_.pictureBytes || params_.pictureBytes > INT32_MAX) return CG_INIT_FAILURE;
        if (params_.session) {
            return !params_.session->hasPlayback() && params_.session->hasRecorder(params_.recorderIndex)
                ? CG_SUCCESS : CG_INIT_FAILURE;
        }
        return params_.stream && params_.timeoutTicks <= INT32_MAX ? CG_SUCCESS : CG_INIT_FAILURE;
    }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        if (params_.session) return recordLivePicture(std::move(event));
        if (event.event_id != selectors[picture] || !event.wellFormed<uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
        return event.apply<uint32_t, BufferPtr>(&SdsPictureSink::writePicture, *this);
    }

    int32_t lastSdsStatus() const { return lastStatus_; }

private:
    /** @brief Drop the event while idle and attempt one bounded write while recording. */
    cg_status recordLivePicture(Event&& event) {
        auto& session = *params_.session;
        const auto write = session.recordingWrite(params_.recorderIndex);
        if (!write.stream) {
            lastStatus_ = SDS_OK;
            return CG_SUCCESS;
        }
        if (params_.format == IMAGE_FORMAT_UNSPECIFIED) {
            if (event.event_id != selectors[picture] || !event.wellFormed<uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
            return event.apply<uint32_t, BufferPtr>([&](uint32_t timeslot, BufferPtr pixels) {
                return image::readBuffer(pixels, [&](const std::byte* data, uint32_t size) {
                    if (size != params_.pictureBytes) return CG_BUFFER_ERROR;
                    lastStatus_ = sdsWrite(write.stream, timeslot, data, size);
                    return CG_SUCCESS;
                });
            });
        }
        return image::receive(std::move(event), params_.format, [&](BufferPtr frame) {
            return image::read(frame, params_.format, [&](const image::Metadata& meta, const std::byte* pixels) {
                if (uint64_t{meta.stride} * meta.height != params_.pictureBytes) return CG_BUFFER_ERROR;
                if (recordingSequence_ != session.recordingSequence()) {
                    recordingSequence_ = session.recordingSequence();
                    firstCaptureTick_ = meta.captureTick;
                }
                // Preserve elapsed camera time and omit the in-memory image header from SDS.
                const auto elapsed = uint64_t{meta.captureTick - firstCaptureTick_} * 1000;
                const auto timeslot = static_cast<uint32_t>(elapsed / osKernelGetTickFreq());
                lastStatus_ = sdsWrite(write.stream, timeslot, pixels, params_.pictureBytes);
                return CG_SUCCESS;
            });
        });
    }

    cg_status writePicture(uint32_t timeslot, BufferPtr pixels) {
        if (!pixels) return CG_BUFFER_ERROR;
        bool lockError = false;
        const auto result = pixels.lock_shared(lockError, [&](const RawBuffer& buffer) {
            if (buffer.buf_size != params_.pictureBytes) return CG_BUFFER_ERROR;
            const auto* data = buffer.buffer();
            if (!data) return CG_BUFFER_ERROR;

            const auto deadline = osKernelGetTickCount() + params_.timeoutTicks;
            for (;;) {
                lastStatus_ = sdsWrite(params_.stream, timeslot, data, params_.pictureBytes);
                if (lastStatus_ == static_cast<int32_t>(params_.pictureBytes)) return CG_SUCCESS;
                const auto status = sds_node_detail::waitToRetry(
                    lastStatus_, SDS_NO_SPACE, CG_BUFFER_OVERFLOW, deadline);
                if (status != CG_SUCCESS) return status;
            }
        });
        return lockError ? CG_OS_ERROR : result;
    }

    const SdsPictureSinkParams params_;
    uint32_t recordingSequence_ = 0;
    uint32_t firstCaptureTick_ = 0;
    int32_t lastStatus_ = SDS_OK;
};
