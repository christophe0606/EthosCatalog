// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "SdsRunService.hpp"
#include "sdsio_client.h"

namespace {
constexpr uint32_t stopFlags = SDS_FLAG_RESET | SDS_FLAG_TERMINATE;

void delayMs(uint32_t milliseconds)
{
    const auto ticks = (uint64_t(osKernelGetTickFreq()) * milliseconds + 999) / 1000;
    osDelay(static_cast<uint32_t>(ticks));
}
}

SdsRunService::SdsRunService(SdsSession::Endpoint* playback, SdsSession::Endpoint* recorders,
                             size_t recorderCount, Config config)
    : playback_(playback), recorders_(recorders), recorderCount_(recorderCount), config_(config)
{
}

int SdsRunService::init(StreamRunState* run)
{
    if (!run) return SDS_ERROR_PARAMETER;
    if (session_) return SDS_ERROR;
    if (!playback_) {
        // USB enumeration can wait for a host. Defer it until the live workers are running.
        session_.emplace(playback_, recorders_, recorderCount_, *run);
        sdsState = SDS_STATE_INACTIVE;
        return SDS_OK;
    }
    int status;
    while ((status = sdsInit(nullptr)) == SDS_ERROR_IO) {
        // SDS 3.1 can leave the USB client open after an enumeration timeout.
        status = sdsioClientUninit();
        if (status != SDS_OK) return status;
        delayMs(250);
    }
    if (status == SDS_OK) {
        transportReady_ = true;
        session_.emplace(playback_, recorders_, recorderCount_, *run);
    }
    return status;
}

void SdsRunService::uninit()
{
    if (!session_) return;
    session_->close();
    if (transportReady_) sdsUninit();
    transportReady_ = false;
    // A close may fail after a host disconnect. Transport teardown invalidates
    // those handles even when there was no acknowledgement from the host.
    if (playback_) playback_->stream = nullptr;
    for (size_t index = 0; index < recorderCount_; ++index) recorders_[index].stream = nullptr;
    session_.reset();
}

int SdsRunService::prepareRun()
{
    if (!playback_) return CG_SUCCESS;
    for (;;) {
        sdsExchange();
        const uint32_t flags = sdsFlags;
        onHostFlags(flags);
        const bool resetting = (flags & SDS_FLAG_RESET) != 0;
        if (resetting) onResetRequested();
        if (flags & SDS_FLAG_TERMINATE) return terminate();
        if (resetting) sdsFlagsModify(0, SDS_FLAG_RESET | SDS_FLAG_START);

        if (sdsState == SDS_STATE_STOP_DONE || !(flags & SDS_FLAG_ALIVE)) {
            sdsState = SDS_STATE_INACTIVE;
        } else {
            sdsState = SDS_STATE_CONNECTED;
            if ((flags & SDS_FLAG_START) && !resetting) {
                const bool liveRecording = !(flags & SDS_FLAG_PLAYBACK);
                if (liveRecording && !config_.allowLiveRecording) {
                    sdsFlagsModify(0, SDS_FLAG_START);
                } else {
                    const int status =
                        session_->startPattern(flags, config_.playbackFlagSettleMs, liveRecording);
                    if (status == SDS_OK) {
                        onRunStarted();
                        return CG_SUCCESS;
                    }
                    if (!config_.retryOpenFailure) return status;
                    const int close = session_->finishPattern(config_.clearFlagsOnClose);
                    if (close != SDS_OK) return close;
                }
            }
        }
        delayMs(config_.idlePollMs);
    }
}

int SdsRunService::poll()
{
    if (!playback_) return pollRecording();
    const bool ioError = sdsExchange() == SDS_ERROR_IO;
    const uint32_t flags = sdsFlags;
    onHostFlags(flags);
    if (ioError) return CG_BUFFER_ERROR;
    constexpr uint32_t running = SDS_FLAG_ALIVE | SDS_FLAG_START;
    const bool playbackRequested = (flags & SDS_FLAG_PLAYBACK) != 0;
    return (flags & running) != running || (flags & stopFlags) ||
        playbackRequested != session_->playingBack()
        ? CG_STOP_SCHEDULER : CG_SUCCESS;
}

/** @brief Toggle recorders without parking, resetting or resuming the live graph. */
int SdsRunService::pollRecording()
{
    if (!transportReady_) {
        const int status = sdsInit(nullptr);
        if (status == SDS_ERROR_IO) sdsioClientUninit();
        if (status != SDS_OK) return CG_SUCCESS;
        transportReady_ = true;
    }

    const bool ioError = sdsExchange() == SDS_ERROR_IO;
    const uint32_t flags = sdsFlags;
    onHostFlags(flags);
    if (flags & SDS_FLAG_TERMINATE) return CG_STOP_SCHEDULER;

    constexpr uint32_t recording = SDS_FLAG_ALIVE | SDS_FLAG_START;
    const bool requested = (flags & recording) == recording &&
        !(flags & (SDS_FLAG_PLAYBACK | SDS_FLAG_RESET)) && !ioError;

    if (flags & SDS_FLAG_RESET) sdsFlagsModify(0, SDS_FLAG_RESET | SDS_FLAG_START);
    if (sdsState == SDS_STATE_STOP_REQ || (sdsState == SDS_STATE_ACTIVE && !requested)) {
        // A failed close leaves the handles in the session for a later retry, with writes disabled.
        session_->finishPattern(config_.clearFlagsOnClose);
    } else if (sdsState != SDS_STATE_ACTIVE) {
        sdsState = (flags & SDS_FLAG_ALIVE) && !ioError ? SDS_STATE_CONNECTED : SDS_STATE_INACTIVE;
        if (requested && session_->startPattern(flags) != SDS_OK) {
            session_->finishPattern(config_.clearFlagsOnClose);
        } else if (flags & SDS_FLAG_PLAYBACK) {
            sdsFlagsModify(0, SDS_FLAG_START);
        }
    }
    return CG_SUCCESS;
}

int SdsRunService::finishRun(int result)
{
    if (!playback_) {
        if (sdsState == SDS_STATE_ACTIVE || sdsState == SDS_STATE_STOP_REQ) {
            const int close = session_->finishPattern(config_.clearFlagsOnClose);
            if (close != SDS_OK && result == CG_STOP_SCHEDULER) return close;
        }
        if (transportReady_ && (sdsFlags & SDS_FLAG_TERMINATE)) return terminate();
        return result == CG_SUCCESS ? CG_STOP_SCHEDULER : result;
    }
    const int close = session_->finishPattern(config_.clearFlagsOnClose);
    if (result == CG_STOP_SCHEDULER) result = CG_SUCCESS;
    onRunFinished(result, close);
    if (sdsFlags & SDS_FLAG_RESET) onResetRequested();
    if (close != SDS_OK) return close;
    if (sdsFlags & SDS_FLAG_TERMINATE) return terminate();
    return runResult(result);
}

int SdsRunService::terminate()
{
    sdsFlagsModify(0, SDS_FLAG_TERMINATE | SDS_FLAG_START);
    sdsExchange();
    return CG_STOP_SCHEDULER;
}
