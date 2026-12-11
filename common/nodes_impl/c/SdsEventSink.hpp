// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "EventQueue.hpp"
#include "SdsSession.hpp"
#include "StreamBufferPool.hpp"
#include <atomic>

/** @brief Write each event's timestamp and opaque buffer as one SDS record. */
class SdsEventSink : public StreamNode {
public:
    explicit SdsEventSink(const SdsEventSinkParams& params) : SdsEventSink(nullptr, params) {}

    SdsEventSink(EventQueue* queue, const SdsEventSinkParams& params)
        : params_(params), queue_(queue), blockDone_(queue) {}

    cg_status init() override {
        if (params_.recordBytes > INT32_MAX) return CG_INIT_FAILURE;
        if (params_.session) {
            if (!params_.session->hasRecorder(params_.recorderIndex)) return CG_INIT_FAILURE;
            if (!params_.session->hasPlayback()) return CG_SUCCESS;
            return params_.timeoutTicks <= INT32_MAX ? CG_SUCCESS : CG_INIT_FAILURE;
        }
        return params_.stream && params_.timeoutTicks <= INT32_MAX ? CG_SUCCESS : CG_INIT_FAILURE;
    }

    void subscribe(int port, StreamNode& dst, int dstPort) final {
        if (queue_ && port == 0) blockDone_.subscribe(dst, dstPort);
    }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        const auto status = record(std::move(event));
        // The payload is released before asking a producer to acquire another block.
        if (status != CG_SUCCESS || !queue_ || queue_->mustPause()) return status;
        Event done(kDo, kNormalPriority);
        if (!done) return CG_MEMORY_ALLOCATION_FAILURE;
        return blockDone_.sendAsync(std::move(done)) || queue_->mustPause()
            ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
    }

    /** @brief Control subsequent writes without changing the stream or session state. */
    void setRecordingEnabled(bool enabled) { recordingEnabled_.store(enabled, std::memory_order_relaxed); }

    int32_t lastSdsStatus() const { return lastStatus_; }

protected:
    /** @brief Decode a timestamped buffer. Adapters can supply a timestamp and payload slice. */
    virtual cg_status writeEvent(Event&& event, sdsId_t stream, bool live) {
        if (!event.wellFormed<uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
        return event.apply<uint32_t, BufferPtr>([&](uint32_t timeslot, BufferPtr payload) {
            return stream_buffer::read(payload, [&](const std::byte* data, uint32_t size) {
                return writeRecord(stream, live, timeslot, data, size);
            });
        });
    }

    /** @brief Write an opaque payload whose buffer stays locked for this call. */
    cg_status writeRecord(sdsId_t stream, bool live, uint32_t timeslot, const std::byte* data, uint32_t size) {
        if (!size || size > INT32_MAX || (params_.recordBytes && size != params_.recordBytes))
            return CG_BUFFER_ERROR;
        if (live) {
            // Backpressure may drop a live record so capture can continue.
            lastStatus_ = sdsWrite(stream, timeslot, data, size);
            return CG_SUCCESS;
        }
        const auto deadline = osKernelGetTickCount() + params_.timeoutTicks;
        for (;;) {
            lastStatus_ = sdsWrite(stream, timeslot, data, size);
            if (lastStatus_ == static_cast<int32_t>(size)) return CG_SUCCESS;
            const auto status = sds_node_detail::waitToRetry(
                lastStatus_, SDS_NO_SPACE, CG_BUFFER_OVERFLOW, deadline);
            if (status != CG_SUCCESS) return status;
        }
    }

    const SdsEventSinkParams params_;

private:
    cg_status record(Event event) {
        if (!recordingEnabled_.load(std::memory_order_relaxed)) {
            lastStatus_ = SDS_OK;
            return CG_SUCCESS;
        }
        if (!params_.session) {
            return params_.stream ? writeEvent(std::move(event), params_.stream, false) : CG_BUFFER_ERROR;
        }
        auto& session = *params_.session;
        if (!session.playingBack()) {
            const auto write = session.recordingWrite(params_.recorderIndex);
            if (write.stream) return writeEvent(std::move(event), write.stream, true);
        } else if (session.recorderSelected(params_.recorderIndex)) {
            const auto stream = session.recorderStream(params_.recorderIndex);
            return stream ? writeEvent(std::move(event), stream, false) : CG_BUFFER_ERROR;
        }
        lastStatus_ = SDS_OK;
        return CG_SUCCESS;
    }

    EventQueue* const queue_;
    EventOutput blockDone_;
    int32_t lastStatus_ = SDS_OK;
    std::atomic<bool> recordingEnabled_{true};
};
