// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsEndpoint.hpp"
#include "StreamRunState.hpp"
#include <cstddef>

// One host session shared by a graph's SDS endpoints. The application opens
// and closes streams with the graph parked. The dataflow thread owns timing.
class SdsSession {
public:
    struct Endpoint {
        const char* name;
        void* buffer;
        uint32_t bufferSize;
        sdsId_t stream = nullptr;
    };

    SdsSession(Endpoint* playback, Endpoint* recorders, size_t recorderCount,
               StreamRunState& run)
        : playback_(playback), recorders_(recorders), recorderCount_(recorderCount), run_(run) {}

    SdsSession(const SdsSession&) = delete;
    SdsSession& operator=(const SdsSession&) = delete;

    int32_t open() {
        if (playbackStream()) return SDS_ERROR;
        for (size_t index = 0; index < recorderCount_; ++index) {
            if (recorderStream(index)) return SDS_ERROR;
        }
        timing_ = {};
        if (playback_ && !openEndpoint(*playback_, sdsModeRead)) return SDS_ERROR;
        for (size_t index = 0; index < recorderCount_; ++index) {
            if (!openEndpoint(recorders_[index], sdsModeWrite)) {
                const int32_t cleanup = close();
                return cleanup == SDS_OK ? SDS_ERROR : cleanup;
            }
        }
        ++recordingSequence_;
        return SDS_OK;
    }

    int32_t close() {
        int32_t result = SDS_OK;
        for (size_t index = 0; index < recorderCount_; ++index) {
            const int32_t status = closeEndpoint(recorders_[index]);
            if (result == SDS_OK) result = status;
        }
        return result == SDS_OK && playback_ ? closeEndpoint(*playback_) : result;
    }

    int32_t startPattern() {
        sdsState = SDS_STATE_START;
        const int32_t result = open();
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
    bool hasRecorder(size_t index) const { return index < recorderCount_; }
    sdsId_t playbackStream() const { return playback_ ? playback_->stream : nullptr; }
    sdsId_t recorderStream(size_t index) const {
        return hasRecorder(index) ? recorders_[index].stream : nullptr;
    }
    SdsPlaybackTiming& timing() { return timing_; }
    const SdsPlaybackTiming& timing() const { return timing_; }
    void endOfInput() { run_.endOfInput = true; }
    void excludePlaybackWait(uint32_t ticks) { run_.timing.excludedTicks += ticks; }
    uint32_t recordingSequence() const { return recordingSequence_; }

private:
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
    uint32_t recordingSequence_ = 0;
};
