// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CameraCaptureSession.hpp"
#include "NodeSupport.hpp"

template <typename OUT, int count>
class CameraCapture : public GenericSource<OUT, count> {
public:
    CameraCapture(FIFOBase<OUT>& output, const CameraCaptureParams& params)
        : GenericSource<OUT, count>(output), camera_(params.hw_.camera) {
        static_assert(count == 1 && std::is_same_v<OUT, Rgb565Image>);
    }

    cg_status init() final { return camera_ ? CG_SUCCESS : CG_INIT_FAILURE; }

    int run() final {
        Rgb565Image image{};
        const int status = camera_->acquire(image);
        if (status) return status;
        *this->getWriteBuffer() = image;
        return CG_SUCCESS;
    }

private:
    CameraCaptureSession* const camera_;
};
