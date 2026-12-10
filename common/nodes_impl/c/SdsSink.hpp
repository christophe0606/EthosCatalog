// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsSession.hpp"

template<typename IN, int inputSamples>
class SdsSink : public GenericSink<IN, inputSamples> {
public:
    SdsSink(FIFOBase<IN>& in, const SdsSinkParams& params)
        : GenericSink<IN, inputSamples>(in), params_(params) {}

    SdsSink(FIFOBase<IN>& in, SdsSession* session, size_t recorderIndex, uint32_t periodMs)
        : GenericSink<IN, inputSamples>(in), params_{nullptr, session ? &session->timing() : nullptr},
          session_(session), recorderIndex_(recorderIndex), periodMs_(periodMs) {}

    cg_status init() final {
        if (!session_) return params_.stream && params_.timing ? CG_SUCCESS : CG_INIT_FAILURE;
        if (!session_->hasRecorder(recorderIndex_)) return CG_INIT_FAILURE;
        return session_->hasPlayback() || periodMs_ ? CG_SUCCESS : CG_INIT_FAILURE;
    }

    int run() final {
        if (session_ && !session_->hasPlayback()) return recordLiveBlock();
        const auto stream = session_ ? session_->recorderStream(recorderIndex_) : params_.stream;
        if (!stream) return CG_BUFFER_ERROR;
        const auto& timing = *params_.timing;
        if (!timing.started) return CG_BUFFER_ERROR;

        // Keep this block queued until SDS has accepted the entire record.
        const IN* in = this->getReadBuffer(0);
        for (;;) {
            lastStatus_ = sdsWrite(stream, timing.timeslot, in, bytes_);
            if (lastStatus_ == bytes_) break;
            const auto status = sds_node_detail::waitToRetry(
                lastStatus_, SDS_NO_SPACE, CG_BUFFER_OVERFLOW, timing.nextReleaseTick);
            if (status != CG_SUCCESS) return status;
        }
        this->getReadBuffer();
        return CG_SUCCESS;
    }

    // The caller binds a new handle while the scheduler is stopped or paused.
    void bindStream(sdsId_t stream) {
        params_.stream = stream;
        lastStatus_ = SDS_OK;
    }

    int32_t lastSdsStatus() const { return lastStatus_; }

private:
    /** @brief Always drain the FIFO so live dataflow can continue across host stop. */
    int recordLiveBlock() {
        const IN* in = this->getReadBuffer();
        const auto write = session_->recordingWrite(recorderIndex_);
        if (!write.stream) {
            lastStatus_ = SDS_OK;
            return CG_SUCCESS;
        }
        if (recordingSequence_ != session_->recordingSequence()) {
            recordingSequence_ = session_->recordingSequence();
            recordTimeslot_ = 0;
        }
        // A full or busy SDS ring must not stall the live graph. Keep its time gap.
        lastStatus_ = sdsWrite(write.stream, recordTimeslot_, in, bytes_);
        recordTimeslot_ += periodMs_;
        return CG_SUCCESS;
    }

    static constexpr int32_t bytes_ = sds_node_detail::recordBytes<IN, inputSamples>();
    SdsSinkParams params_;
    SdsSession* session_ = nullptr;
    size_t recorderIndex_ = 0;
    uint32_t periodMs_ = 0;
    uint32_t recordTimeslot_ = 0;
    uint32_t recordingSequence_ = 0;
    int32_t lastStatus_ = SDS_OK;
};
