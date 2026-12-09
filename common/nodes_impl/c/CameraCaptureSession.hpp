// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ImageTypes.h"
#include "cmsis_os2.h"

class CameraCaptureSession {
public:
    static constexpr int ownership_error = -820;

    struct Progress {
        uint32_t frames;
        uint32_t first_tick;
        uint32_t started;
        int status;
    };

    // A positive prefetch wait creates a worker. The caller owns the aligned
    // DMA buffer and keeps it alive until uninit() returns.
    int init(uint16_t* pixels, uint32_t capture_timeout, uint32_t prefetch_wait = 0);
    void uninit();

    // One scheduler thread calls acquire() and release(). Downstream releases
    // the image after its final pixel read, which starts optional prefetch.
    int acquire(Rgb565Image& image);
    int release();
    const Progress& progress() const { return progress_; }

private:
    static void worker(void* context);
    void capture();
    int request();

    uint16_t* pixels_ = nullptr;
    uint32_t capture_timeout_ = 0;
    uint32_t prefetch_wait_ = 0;
    osEventFlagsId_t events_ = nullptr;
    osThreadId_t thread_ = nullptr;
    bool pending_ = false;
    bool held_ = false;
    uint32_t capture_tick_ = 0;
    uint32_t capture_started_ = 0;
    int capture_status_ = 0;
    Progress progress_{};
};
