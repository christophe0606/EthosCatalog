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
    int status;
    while ((status = sdsInit(nullptr)) == SDS_ERROR_IO) {
        // SDS 3.1 can leave the USB client open after an enumeration timeout.
        status = sdsioClientUninit();
        if (status != SDS_OK) return status;
        delayMs(250);
    }
    if (status == SDS_OK) session_.emplace(playback_, recorders_, recorderCount_, *run);
    return status;
}

void SdsRunService::uninit()
{
    if (!session_) return;
    session_->close();
    sdsUninit();
    // A close may fail after a host disconnect. Transport teardown invalidates
    // those handles even when there was no acknowledgement from the host.
    if (playback_) playback_->stream = nullptr;
    for (size_t index = 0; index < recorderCount_; ++index) recorders_[index].stream = nullptr;
    session_.reset();
}

int SdsRunService::prepareRun()
{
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
                if (!matchesPlayback(flags)) {
                    sdsFlagsModify(0, SDS_FLAG_START);
                } else {
                    const int status = session_->startPattern();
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
    const bool ioError = sdsExchange() == SDS_ERROR_IO;
    const uint32_t flags = sdsFlags;
    onHostFlags(flags);
    if (ioError) return CG_BUFFER_ERROR;
    constexpr uint32_t running = SDS_FLAG_ALIVE | SDS_FLAG_START;
    return (flags & running) != running || (flags & stopFlags) ||
           (config_.checkPlaybackDuringRun && !matchesPlayback(flags))
        ? CG_STOP_SCHEDULER : CG_SUCCESS;
}

int SdsRunService::finishRun(int result)
{
    const int close = session_->finishPattern(config_.clearFlagsOnClose);
    if (result == CG_STOP_SCHEDULER) result = CG_SUCCESS;
    onRunFinished(result, close);
    if (sdsFlags & SDS_FLAG_RESET) onResetRequested();
    if (close != SDS_OK) return close;
    if (sdsFlags & SDS_FLAG_TERMINATE) return terminate();
    return runResult(result);
}

bool SdsRunService::matchesPlayback(uint32_t flags) const
{
    return ((flags & SDS_FLAG_PLAYBACK) != 0) == session_->hasPlayback();
}

int SdsRunService::terminate()
{
    sdsFlagsModify(0, SDS_FLAG_TERMINATE | SDS_FLAG_START);
    sdsExchange();
    return CG_STOP_SCHEDULER;
}
