// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsPictureEndpoint.hpp"
#include "SdsSession.hpp"
#include <atomic>

class SdsPictureSink : public StreamNode {
public:
    enum Selector { picture };
    static std::array<uint16_t, 1> selectors;

    explicit SdsPictureSink(const SdsPictureSinkParams& params) : SdsPictureSink(nullptr, params) {}

    SdsPictureSink(EventQueue* queue, const SdsPictureSinkParams& params)
        : queue_(queue), frameDone_(queue), params_(params) {}

    cg_status init() final {
        if (!params_.pictureBytes || params_.pictureBytes > INT32_MAX) return CG_INIT_FAILURE;
        if (params_.session) {
            if (!params_.session->hasRecorder(params_.recorderIndex)) return CG_INIT_FAILURE;
            if (!params_.session->hasPlayback()) return CG_SUCCESS;
            return params_.format == IMAGE_FORMAT_UNSPECIFIED && params_.timeoutTicks <= INT32_MAX
                ? CG_SUCCESS : CG_INIT_FAILURE;
        }
        return params_.stream && params_.timeoutTicks <= INT32_MAX ? CG_SUCCESS : CG_INIT_FAILURE;
    }

    void subscribe(int port, StreamNode& dst, int dstPort) final {
        if (queue_ && port == 0) frameDone_.subscribe(dst, dstPort);
    }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        const auto status = record(std::move(event));
        // A recorder-only graph can request its next capture even while SDS is idle.
        return status == CG_SUCCESS && queue_ ? frameDone_.post(kDo) : status;
    }

    /** @brief Control subsequent writes without changing the stream or session state. */
    void setRecordingEnabled(bool enabled) { recordingEnabled_.store(enabled, std::memory_order_relaxed); }

    int32_t lastSdsStatus() const { return lastStatus_; }

private:
    // Own the event until the write or drop finishes, so the frame lease is
    // released before a completion notification requests another capture.
    cg_status record(Event event) {
        if (!recordingEnabled_.load(std::memory_order_relaxed)) {
            lastStatus_ = SDS_OK;
            return CG_SUCCESS;
        }
        auto stream = params_.stream;
        if (params_.session) {
            auto& session = *params_.session;
            if (!session.hasPlayback()) return recordLivePicture(std::move(event));
            if (!session.recorderSelected(params_.recorderIndex)) {
                lastStatus_ = SDS_OK;
                return CG_SUCCESS;
            }
            stream = session.recorderStream(params_.recorderIndex);
        }
        if (!stream) return CG_BUFFER_ERROR;
        if (event.event_id != selectors[picture] || !event.wellFormed<uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
        return event.apply<uint32_t, BufferPtr>([&](uint32_t timeslot, BufferPtr pixels) {
            return writePicture(stream, timeslot, pixels);
        });
    }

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
                auto timeslot = meta.timeslot;
                if (!params_.preserveSourceTimeslot) {
                    if (recordingSequence_ != session.recordingSequence()) {
                        recordingSequence_ = session.recordingSequence();
                        firstCaptureTick_ = meta.captureTick;
                    }
                    const auto elapsed = uint64_t{meta.captureTick - firstCaptureTick_} * 1000;
                    timeslot = static_cast<uint32_t>(elapsed / osKernelGetTickFreq());
                }
                lastStatus_ = sdsWrite(write.stream, timeslot, pixels, params_.pictureBytes);
                return CG_SUCCESS;
            });
        });
    }

    /** @brief Keep the payload leased until a bounded playback write completes. */
    cg_status writePicture(sdsId_t stream, uint32_t timeslot, const BufferPtr& pixels) {
        return image::readBuffer(pixels, [&](const std::byte* data, uint32_t size) {
            if (size != params_.pictureBytes) return CG_BUFFER_ERROR;
            const auto deadline = osKernelGetTickCount() + params_.timeoutTicks;
            for (;;) {
                lastStatus_ = sdsWrite(stream, timeslot, data, size);
                if (lastStatus_ == static_cast<int32_t>(params_.pictureBytes)) return CG_SUCCESS;
                const auto status = sds_node_detail::waitToRetry(
                    lastStatus_, SDS_NO_SPACE, CG_BUFFER_OVERFLOW, deadline);
                if (status != CG_SUCCESS) return status;
            }
        });
    }

    EventQueue* const queue_;
    image::Output frameDone_;
    const SdsPictureSinkParams params_;
    uint32_t recordingSequence_ = 0;
    uint32_t firstCaptureTick_ = 0;
    int32_t lastStatus_ = SDS_OK;
    std::atomic<bool> recordingEnabled_{true};
};
