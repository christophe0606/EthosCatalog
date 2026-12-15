// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "MicrophoneCapture.hpp"

template<typename OUT, int outputSamples>
class MicrophoneSource : public GenericSource<OUT, outputSamples> {
public:
    MicrophoneSource(FIFOBase<OUT>& out, const MicrophoneSourceParams& params)
        : GenericSource<OUT, outputSamples>(out), hw_(params.hw_),
          capture_({hw_->microphone_start, hw_->microphone_read, hw_->microphone_block_samples}) {
        static_assert(std::is_same_v<OUT,int16_t> && outputSamples > 0);
    }
    cg_status init() final {
        return hw_->stats ? capture_.init() : CG_INIT_FAILURE;
    }
    int run() final {
        const int status = capture_.read(this->getWriteBuffer(0));
        if (status != CG_SUCCESS) return status;
        this->getWriteBuffer();
        hw_->stats->audio_started = osKernelGetSysTimerCount();
        ++hw_->stats->audio_blocks;
        return CG_SUCCESS;
    }
private:
    HardwareParams *hw_;
    MicrophoneCapture<outputSamples> capture_;
};
