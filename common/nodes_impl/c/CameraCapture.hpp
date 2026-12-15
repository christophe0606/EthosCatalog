// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CameraCaptureSession.hpp"
#include "NodeSupport.hpp"

class CameraCapture : public StreamNode {
public:
    CameraCapture(EventQueue* queue, const CameraCaptureParams& params)
        : camera_(params.hw_->camera), frames_(queue) {}

    cg_status init() final { return camera_ ? CG_SUCCESS : CG_INIT_FAILURE; }

    void subscribe(int, StreamNode& dst, int port) final { frames_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0 || event.event_id != kDo) return CG_BUFFER_ERROR;
        BufferPtr frame;
        const int status = camera_->acquire(frame);
        return status ? static_cast<cg_status>(status) : frames_.postImage(IMAGE_FORMAT_RGB565, std::move(frame));
    }

private:
    CameraCaptureSession* const camera_;
    buffer::Output frames_;
};
