// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "SdsSession.hpp"

template<typename OUT, int outputSamples>
class SdsSource : public GenericSource<OUT, outputSamples> {
public:
    SdsSource(FIFOBase<OUT>& out, const SdsSourceParams& params)
        : GenericSource<OUT, outputSamples>(out), params_(params) {}

    SdsSource(FIFOBase<OUT>& out, SdsSession* session, uint32_t sampleRate, uint32_t framesPerRecord)
        : GenericSource<OUT, outputSamples>(out),
          params_{nullptr, session ? &session->timing() : nullptr, sampleRate, framesPerRecord},
          session_(session) {}

    SdsSource(FIFOBase<OUT>& out, SdsSession* session, SdsRecordedPlayback recorded)
        : GenericSource<OUT, outputSamples>(out), params_{nullptr, session ? &session->timing() : nullptr},
          session_(session), recorded_(recorded) {}

    cg_status init() override {
        if (!(session_ ? session_->hasPlayback() : params_.stream != nullptr) || !params_.timing) {
            return CG_INIT_FAILURE;
        }
        if (recorded_.maxGapMs) {
            const auto read = ticksForMs(recorded_.readTimeoutMs);
            const auto write = ticksForMs(recorded_.writeTimeoutMs);
            const auto gap = ticksForMs(recorded_.maxGapMs);
            if (!read || read > INT32_MAX || !write || write > INT32_MAX || !gap || gap > INT32_MAX) {
                return CG_INIT_FAILURE;
            }
            readTimeoutTicks_ = static_cast<uint32_t>(read);
            periodTicks_ = static_cast<uint32_t>(write);
            *params_.timing = {};
            return CG_SUCCESS;
        }
        if (!params_.sampleRate ||
            !params_.framesPerRecord || outputSamples % params_.framesPerRecord != 0) {
            return CG_INIT_FAILURE;
        }
        const uint64_t ticks = uint64_t{params_.framesPerRecord} * osKernelGetTickFreq();
        const uint64_t milliseconds = uint64_t{params_.framesPerRecord} * 1000;
        const uint64_t periodTicks = ticks / params_.sampleRate;
        if (!periodTicks || periodTicks > INT32_MAX || ticks % params_.sampleRate ||
            milliseconds % params_.sampleRate || milliseconds / params_.sampleRate > UINT32_MAX) {
            return CG_INIT_FAILURE;
        }
        periodTicks_ = static_cast<uint32_t>(periodTicks);
        periodMs_ = static_cast<uint32_t>(milliseconds / params_.sampleRate);
        *params_.timing = {};
        return CG_SUCCESS;
    }

    int run() override {
        // A synchronous source must publish a complete block on success.
        if (!(sdsFlags & SDS_FLAG_PLAYBACK)) {
            // A host mode change can arrive before the service parks the graph.
            return recorded_.maxGapMs ? CG_STOP_SCHEDULER : CG_BUFFER_ERROR;
        }
        return playBlock();
    }

    // Bind a new recording after initialization, while the scheduler is stopped or paused.
    void bindStream(sdsId_t stream) {
        params_.stream = stream;
        lastStatus_ = SDS_OK;
        *params_.timing = {};
    }

    int32_t lastSdsStatus() const { return lastStatus_; }

protected:
    /** @brief Read a block when the run service has already selected Playback. */
    int playBlock() {
        const auto stream = session_ ? session_->playbackStream() : params_.stream;
        if (!stream) return CG_BUFFER_ERROR;
        auto& timing = *params_.timing;
        timing.pacingTimerCounts = 0;
        const uint32_t deadline = recorded_.maxGapMs ? osKernelGetTickCount() + readTimeoutTicks_
            : timing.started ? timing.nextReleaseTick : osKernelGetTickCount() + periodTicks_;
        // Obtain the write address without publishing samples to the FIFO yet.
        OUT* out = this->getWriteBuffer(0);
        uint32_t timeslot = 0;
        for (;;) {
            if (recorded_.maxGapMs && session_->stopRequested()) return CG_STOP_SCHEDULER;
            lastStatus_ = sdsRead(stream, &timeslot, out, bytes_);
            if (lastStatus_ == bytes_) break;
            if (lastStatus_ == SDS_EOS) {
                if (session_) session_->endOfInput();
                return CG_STOP_SCHEDULER;
            }
            const auto status = sds_node_detail::waitToRetry(
                lastStatus_, SDS_NO_DATA, CG_BUFFER_UNDERFLOW, deadline);
            if (status != CG_SUCCESS) return status;
        }

        if (timing.started) {
            const auto intervalMs = timeslot - timing.timeslot;
            if (recorded_.maxGapMs) {
                const auto status = paceRecorded(intervalMs, timing);
                if (status != CG_SUCCESS) return status;
            } else {
                if (intervalMs != periodMs_) return CG_BUFFER_ERROR;
                if (sds_node_detail::ticksUntil(deadline) > 0) {
                    const auto start = osKernelGetSysTimerCount();
                    if (osDelayUntil(deadline) != osOK && sds_node_detail::ticksUntil(deadline) > 0) {
                        return CG_OS_ERROR;
                    }
                    timing.pacingTimerCounts = osKernelGetSysTimerCount() - start;
                }
            }
        }

        this->getWriteBuffer();
        timing.timeslot = timeslot;
        // Schedule the next release from this one so a delayed graph never emits a burst.
        previousRelease_ = osKernelGetTickCount();
        timing.nextReleaseTick = previousRelease_ + periodTicks_;
        timing.started = true;
        return CG_SUCCESS;
    }

private:
    static uint64_t ticksForMs(uint32_t ms) {
        return (uint64_t{ms} * osKernelGetTickFreq() + 999) / 1000;
    }

    /** @brief Bound gaps between recordings and wake periodically for host stop. */
    cg_status paceRecorded(uint32_t intervalMs, SdsPlaybackTiming& timing) {
        const auto release = previousRelease_ +
            static_cast<uint32_t>(ticksForMs(std::min(intervalMs, recorded_.maxGapMs)));
        auto remaining = sds_node_detail::ticksUntil(release);
        if (remaining <= 0) return CG_SUCCESS;
        const auto start = osKernelGetSysTimerCount();
        do {
            if (session_->stopRequested()) return CG_STOP_SCHEDULER;
            if (osDelay(static_cast<uint32_t>(std::min<int32_t>(remaining, 10))) != osOK) return CG_OS_ERROR;
            remaining = sds_node_detail::ticksUntil(release);
        } while (remaining > 0);
        timing.pacingTimerCounts = osKernelGetSysTimerCount() - start;
        return CG_SUCCESS;
    }

    static constexpr int32_t bytes_ = sds_node_detail::recordBytes<OUT, outputSamples>();
    SdsSourceParams params_;
    SdsSession* session_ = nullptr;
    uint32_t periodTicks_ = 0;
    uint32_t periodMs_ = 0;
    int32_t lastStatus_ = SDS_OK;
    SdsRecordedPlayback recorded_{0};
    uint32_t readTimeoutTicks_ = 0;
    uint32_t previousRelease_ = 0;
};
