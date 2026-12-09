// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "retinaface_model.hpp"

template <typename IN, int inputs, typename OUT, int outputs>
class Inference : public GenericNode<IN, inputs, OUT, outputs> {
public:
    Inference(FIFOBase<IN>& input, FIFOBase<OUT>& output, const InferenceParams& params)
        : GenericNode<IN, inputs, OUT, outputs>(input, output), hardware_(params.hw_) {
        static_assert(inputs == 1 && outputs == 1);
    }

    int run() final {
        const auto frame = *this->getReadBuffer();
        const uint32_t started = osKernelGetSysTimerCount();
        const int result = retinaface_forward(hardware_.model, hardware_.input, heads_);
        if (result) return result;
        const uint32_t elapsed = osKernelGetSysTimerCount() - started;
        auto& stats = *hardware_.stats;
        ++stats.inferred;
        if (elapsed > stats.max_inference_ticks) stats.max_inference_ticks = elapsed;
        *this->getWriteBuffer() = {frame, heads_};
        return CG_SUCCESS;
    }

private:
    HardwareParams hardware_;
    RetinaFaceHead heads_[RETINAFACE_HEAD_COUNT];
};
