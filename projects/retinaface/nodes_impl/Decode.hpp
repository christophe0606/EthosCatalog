// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "retinaface_image.h"

template <typename IN, int inputs, typename OUT, int outputs>
class Decode : public GenericNode<IN, inputs, OUT, outputs> {
public:
    Decode(FIFOBase<IN>& input, FIFOBase<OUT>& output)
        : GenericNode<IN, inputs, OUT, outputs>(input, output) {
        static_assert(inputs == 1 && outputs == 1);
    }

    int run() final {
        const auto prediction = *this->getReadBuffer();
        const uint32_t count = retinaface_decode(prediction.heads, workspace_, boxes_);
        *this->getWriteBuffer() = {prediction.frame, boxes_, count};
        return CG_SUCCESS;
    }

private:
    // Only the one generated decode node uses this workspace. The next frame
    // cannot overwrite it until the display sink completes the current frame.
    alignas(32) inline static ScoredBox workspace_[RETINAFACE_MAX_BOXES]
        __attribute__((section(".bss.retinaface_app")));
    alignas(32) inline static ScoredBox boxes_[RETINAFACE_MAX_BOXES]
        __attribute__((section(".bss.retinaface_app")));
};
