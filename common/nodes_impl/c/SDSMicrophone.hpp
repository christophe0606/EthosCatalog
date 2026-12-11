// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "MicrophoneCapture.hpp"
#include "SdsSource.hpp"

/** @brief Configure a microphone and SDS input with the same PCM sample rate and block size. */
struct SDSMicrophoneParams {
    SdsSession* session = nullptr;
    MicrophoneInput microphone;
    uint32_t sampleRate = 0;  ///< Mono samples per second during Record.
    SdsRecordedPlayback playback{250};
};

/** @brief Generate one PCM block from the input chosen by the run service. */
template<typename OUT, int outputSamples>
class SDSMicrophone : public SdsSource<OUT, outputSamples>, public ContextSwitch {
public:
    SDSMicrophone(FIFOBase<OUT>& out, const SDSMicrophoneParams& params)
        : SdsSource<OUT, outputSamples>(out, params.session, params.playback),
          session_(params.session), microphone_(params.microphone), sampleRate_(params.sampleRate),
          canStop_(params.microphone.stop != nullptr), canPace_(params.playback.maxGapMs != 0) {
        static_assert(std::is_same_v<OUT, int16_t>);
    }

    cg_status init() final {
        if (!sampleRate_ || !canStop_ || !canPace_) return CG_INIT_FAILURE;
        const auto status = SdsSource<OUT, outputSamples>::init();
        return status == CG_SUCCESS ? microphone_.init() : status;
    }

    int pause() final {
        microphone_.stop();
        return CG_SUCCESS;
    }

    int resume() final {
        samplesCaptured_ = 0;
        return CG_SUCCESS;
    }

    int run() final {
        if (session_->stopRequested()) return CG_STOP_SCHEDULER;
        if (session_->playingBack()) return this->playBlock();

        const int status = microphone_.read(this->getWriteBuffer(0));
        if (status != CG_SUCCESS) return status;
        this->getWriteBuffer();
        auto& timing = session_->timing();
        // Derive each block timestamp from the sample count to avoid accumulating rounding error.
        timing.timeslot = static_cast<uint32_t>(samplesCaptured_ * 1000 / sampleRate_);
        timing.started = true;
        samplesCaptured_ += outputSamples;
        return CG_SUCCESS;
    }

private:
    SdsSession* const session_;
    MicrophoneCapture<outputSamples> microphone_;
    const uint32_t sampleRate_;
    const bool canStop_;
    const bool canPace_;
    uint64_t samplesCaptured_ = 0;
};
