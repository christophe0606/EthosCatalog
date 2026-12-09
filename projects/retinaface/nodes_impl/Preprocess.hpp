// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "retinaface_model.hpp"

template <typename IN, int inputs, typename OUT, int outputs>
class Preprocess : public GenericNode<IN, inputs, OUT, outputs> {
public:
    Preprocess(FIFOBase<IN>& input, FIFOBase<OUT>& output, const PreprocessParams& params)
        : GenericNode<IN, inputs, OUT, outputs>(input, output), hardware_(params.hw_) {
        static_assert(inputs == 1 && outputs == 1);
    }

    int run() final {
        auto frame = *this->getReadBuffer();
        if (!hardware_.sds) {
            retinaface_camera_letterbox(frame.pixels, hardware_.preview_pixels);
            frame.pixels = hardware_.preview_pixels;
#ifndef RETINAFACE_SDS
            // Inference and LCD now use the letterbox copy. The camera can
            // refill its sole DMA buffer while those stages run.
            const int result = retinaface_camera_request();
            if (result) return result;
#endif
        }
        retinaface_prepare_input(hardware_.model, frame.pixels, hardware_.input);
        *this->getWriteBuffer() = frame;
        return CG_SUCCESS;
    }

private:
    HardwareParams hardware_;
};
