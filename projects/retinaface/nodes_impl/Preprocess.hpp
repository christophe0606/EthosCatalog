// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "retinaface_model.hpp"
#ifndef RETINAFACE_SDS
#include "CameraCaptureSession.hpp"
#endif

template <typename IN, int inputs, typename OUT, int outputs>
class Preprocess : public GenericNode<IN, inputs, OUT, outputs> {
public:
    Preprocess(FIFOBase<IN>& input, FIFOBase<OUT>& output, const PreprocessParams& params)
        : GenericNode<IN, inputs, OUT, outputs>(input, output), hardware_(params.hw_) {
        static_assert(inputs == 1 && outputs == 1);
    }

    int run() final {
#ifdef RETINAFACE_SDS
        auto frame = *this->getReadBuffer();
#else
        const auto image = *this->getReadBuffer();
        auto& stats = *hardware_.stats;
        stats.first_capture_tick = hardware_.camera->progress().first_tick;
        stats.captured = image.sequence;
        stats.source_status = 0;
        retinaface_camera_letterbox(image.pixels, hardware_.preview_pixels);
        const RetinaFaceFrame frame{hardware_.preview_pixels, image.started, 0};
        // Inference and LCD use the letterbox copy while DMA refills its buffer.
        const int result = hardware_.camera->release();
        if (result) return result;
#endif
        retinaface_prepare_input(hardware_.model, frame.pixels, hardware_.input);
        *this->getWriteBuffer() = frame;
        return CG_SUCCESS;
    }

private:
    HardwareParams hardware_;
};
