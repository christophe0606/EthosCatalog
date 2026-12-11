// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsEndpoint.hpp"
#include "StreamRunState.hpp"
#include <atomic>
#include <cstddef>

/** @brief Own SDS endpoints and coordinate record-only writes with stream teardown. */
class SdsSession {
public:
    struct Endpoint {
        const char* name;
        void* buffer;
        uint32_t bufferSize;
        sdsId_t stream = nullptr;
        /** Host flags that must be set when a pattern starts to open this recorder. */
        uint32_t requiredFlags = 0;
        /** Open this recorder only for live recording, when the session has no playback input. */
        bool recordOnly = false;
    };

    SdsSession(Endpoint* playback, Endpoint* recorders, size_t recorderCount,
               StreamRunState& run)
        : playback_(playback), recorders_(recorders), recorderCount_(recorderCount), run_(run) {}

    SdsSession(const SdsSession&) = delete;
    SdsSession& operator=(const SdsSession&) = delete;

    /** @brief Keep a recording handle valid for one write on a graph worker. */
    class RecordingWrite {
    public:
        RecordingWrite(const RecordingWrite&) = delete;
        RecordingWrite& operator=(const RecordingWrite&) = delete;
        ~RecordingWrite() {
            if (stream) session_.recordingWriters_.fetch_sub(1, std::memory_order_acq_rel);
        }

        const sdsId_t stream;

    private:
        friend class SdsSession;
        RecordingWrite(SdsSession& session, size_t index)
            : stream(session.acquireRecordingStream(index)), session_(session) {}

        SdsSession& session_;
    };

    RecordingWrite recordingWrite(size_t index) { return RecordingWrite(*this, index); }

    int32_t open(uint32_t flags = 0, uint32_t playbackFlagSettleMs = 0,
                 bool recordFromLive = false) {
        if (playbackStream() || (recordingWriters_.load(std::memory_order_relaxed) & recordingEnabled)) {
            return SDS_ERROR;
        }
        for (size_t index = 0; index < recorderCount_; ++index) {
            if (recorderStream(index)) return SDS_ERROR;
        }
        timing_ = {};
        patternFlags_ = flags;
        // Only sessions with a playback input can change modes, while workers are parked.
        if (playback_) recordFromLive_ = recordFromLive;
        if (playingBack()) {
            if (!openEndpoint(*playback_, sdsModeRead)) return SDS_ERROR;
            if (playbackFlagSettleMs) {
                // SDSIO Server applies playlist step flags as it opens the input.
                // It sends the resulting flags asynchronously, separately from OPEN.
                const auto ticks = (uint64_t{playbackFlagSettleMs} * osKernelGetTickFreq() + 999) / 1000;
                const auto status = ticks <= INT32_MAX && osDelay(static_cast<uint32_t>(ticks)) == osOK
                    ? sdsExchange() : SDS_ERROR;
                if (status != SDS_OK) {
                    const auto cleanup = close();
                    return cleanup == SDS_OK ? status : cleanup;
                }
                patternFlags_ = sdsFlags;
            }
        }
        for (size_t index = 0; index < recorderCount_; ++index) {
            if (!recorderSelected(index)) continue;
            if (!openEndpoint(recorders_[index], sdsModeWrite)) {
                const int32_t cleanup = close();
                return cleanup == SDS_OK ? SDS_ERROR : cleanup;
            }
        }
        ++recordingSequence_;
        if (!playingBack()) recordingWriters_.store(recordingEnabled, std::memory_order_release);
        return SDS_OK;
    }

    int32_t close() {
        // Bar new graph writes before closing any handle, then let admitted writes finish.
        recordingWriters_.fetch_and(~recordingEnabled, std::memory_order_acq_rel);
        while (recordingWriters_.load(std::memory_order_acquire) != 0) osDelay(1);
        int32_t result = SDS_OK;
        for (size_t index = 0; index < recorderCount_; ++index) {
            const int32_t status = closeEndpoint(recorders_[index]);
            if (result == SDS_OK) result = status;
        }
        return result == SDS_OK && playback_ ? closeEndpoint(*playback_) : result;
    }

    int32_t startPattern(uint32_t flags = 0, uint32_t playbackFlagSettleMs = 0,
                         bool recordFromLive = false) {
        sdsState = SDS_STATE_START;
        const int32_t result = open(flags, playbackFlagSettleMs, recordFromLive);
        if (result == SDS_OK) sdsState = SDS_STATE_ACTIVE;
        return result;
    }

    int32_t finishPattern(uint32_t clearFlags = 0) {
        sdsState = SDS_STATE_STOP_REQ;
        const int32_t result = close();
        if (result == SDS_OK) {
            sdsState = SDS_STATE_STOP_DONE;
            sdsFlagsModify(0, SDS_FLAG_START | clearFlags);
        }
        return result;
    }

    bool hasPlayback() const { return playback_ != nullptr; }
    /** @brief Check which input the application selected before resuming the graph. */
    bool playingBack() const { return hasPlayback() && !recordFromLive_; }
    bool hasRecorder(size_t index) const { return index < recorderCount_; }
    /** @brief Check selection on the application thread or while the playback graph is running. */
    bool recorderSelected(size_t index) const {
        if (!hasRecorder(index)) return false;
        const auto& recorder = recorders_[index];
        return !(recorder.recordOnly && playingBack()) &&
            (patternFlags_ & recorder.requiredFlags) == recorder.requiredFlags;
    }
    sdsId_t playbackStream() const { return playback_ ? playback_->stream : nullptr; }
    sdsId_t recorderStream(size_t index) const {
        return hasRecorder(index) ? recorders_[index].stream : nullptr;
    }
    SdsPlaybackTiming& timing() { return timing_; }
    const SdsPlaybackTiming& timing() const { return timing_; }
    void endOfInput() { run_.endOfInput = true; }
    /** @brief Let an event source finish a dataflow schedule at the next iteration boundary. */
    void finishInput() { run_.finishRequested.store(true); }
    bool stopRequested() const { return run_.stopRequested.load(); }
    uint32_t recordingSequence() const { return recordingSequence_; }

private:
    static constexpr uint32_t recordingEnabled = uint32_t{1} << 31;

    sdsId_t acquireRecordingStream(size_t index) {
        if (!hasRecorder(index)) return nullptr;
        auto writers = recordingWriters_.load(std::memory_order_relaxed);
        while (writers & recordingEnabled) {
            if (recordingWriters_.compare_exchange_weak(writers, writers + 1,
                    std::memory_order_acquire, std::memory_order_relaxed)) {
                const auto stream = recorders_[index].stream;
                if (!stream) recordingWriters_.fetch_sub(1, std::memory_order_acq_rel);
                return stream;
            }
        }
        return nullptr;
    }

    static bool openEndpoint(Endpoint& endpoint, sdsMode_t mode) {
        endpoint.stream = sdsOpen(endpoint.name, mode, endpoint.buffer, endpoint.bufferSize);
        return endpoint.stream != nullptr;
    }

    static int32_t closeEndpoint(Endpoint& endpoint) {
        if (!endpoint.stream) return SDS_OK;
        const int32_t status = sdsClose(endpoint.stream);
        if (status == SDS_OK) endpoint.stream = nullptr;
        return status;
    }

    Endpoint* playback_;
    Endpoint* recorders_;
    size_t recorderCount_;
    StreamRunState& run_;
    SdsPlaybackTiming timing_{};
    uint32_t patternFlags_ = 0;
    uint32_t recordingSequence_ = 0;
    bool recordFromLive_ = false;
    // The high bit admits writes. The low bits count writes that must finish before close.
    std::atomic<uint32_t> recordingWriters_{0};
};
