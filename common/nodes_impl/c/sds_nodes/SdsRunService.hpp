// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsSession.hpp"
#include "stream_init.hpp"

#include <optional>

/** @brief Manage playback patterns or live recording on the application thread. */
class SdsRunService : public StreamRunService {
public:
    struct Config {
        uint32_t idlePollMs = 100;
        uint32_t clearFlagsOnClose = 0;
        bool retryOpenFailure = true;
        /** Optional wait after opening playback input, then sample the server's playlist flags. */
        uint32_t playbackFlagSettleMs = 0;
        /** Accept Record as a separate run when the graph has sources with live inputs. */
        bool allowLiveRecording = false;
    };

    SdsRunService(SdsSession::Endpoint* playback, SdsSession::Endpoint* recorders,
                  size_t recorderCount, Config config);

    int init(StreamRunState* run);
    void uninit();
    SdsSession& session() { return *session_; }

    int prepareRun() final;
    int poll() final;
    int finishRun(int result) final;

protected:
    virtual void onHostFlags(uint32_t) {}
    virtual void onResetRequested() {}
    virtual void onRunStarted() {}
    // The graph is parked and the SDS close has completed. A normal stop is
    // reported as CG_SUCCESS in the result passed to both finish hooks.
    virtual void onRunFinished(int, int) {}
    virtual int runResult(int result) { return result; }

private:
    int pollRecording();
    static int terminate();

    SdsSession::Endpoint* const playback_;
    SdsSession::Endpoint* const recorders_;
    const size_t recorderCount_;
    const Config config_;
    std::optional<SdsSession> session_;
    bool transportReady_ = false;
};
