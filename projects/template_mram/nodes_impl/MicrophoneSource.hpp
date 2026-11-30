// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../../common/nodes_impl/c/NodeSupport.hpp"
#include "board_nodes.h"
#include "stream_types.h"

template<typename OUT, int outputSamples>
class MicrophoneSource : public GenericSource<OUT, outputSamples> {
public:
    MicrophoneSource(FIFOBase<OUT>& out, const MicrophoneSourceParams& params)
        : GenericSource<OUT, outputSamples>(out), sample_rate_(params.sample_rate) {
        static_assert(std::is_same_v<OUT, int16_t>);
        static_assert(outputSamples > 0 && outputSamples <= MICROPHONE_BLOCK_SAMPLES);
    }

    int run() final {
        if (!started_) {
            const int error = hardware_microphone_start(sample_rate_, outputSamples);
            if (error) return error;
            started_ = true;
        }

        bool discontinuity;
        const int error = microphone_read(this->getWriteBuffer(), &discontinuity);
        if (error) return error;

        stream_stats.audio_started = osKernelGetSysTimerCount();
        ++stream_stats.audio_blocks;
        return CG_SUCCESS;
    }

private:
    uint32_t sample_rate_;
    bool started_ = false;
};
