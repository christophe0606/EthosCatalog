// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "cmsis_os2.h"
#include <atomic>

class CameraCaptureSession {
public:
    static constexpr int ownership_error = -820;

    struct Progress {
        uint32_t frames;
        uint32_t first_tick;
        uint32_t started;
        int status;
    };

    static constexpr uint32_t storageBytes(uint32_t pixelBytes) {
        return 32 + sizeof(buffer::ImageMetadata) + pixelBytes;
    }

    // A positive prefetch wait creates a worker. The caller owns the aligned
    // storage and keeps it and the session alive until all leases are released.
    int init(std::byte* storage, uint32_t storageSize, uint32_t capture_timeout,
             uint32_t prefetch_wait = 0);
    void uninit();

    // The final BufferPtr release returns the DMA buffer and starts optional prefetch.
    int acquire(arm_cmsis_stream::BufferPtr& frame);
    const Progress& progress() const { return progress_; }

private:
    static void worker(void* context);
    void capture();
    int request();
    static void recycle(void* data);

    uint16_t* pixels_ = nullptr;
    std::byte* image_ = nullptr;
    uint32_t capture_timeout_ = 0;
    uint32_t prefetch_wait_ = 0;
    osEventFlagsId_t events_ = nullptr;
    osThreadId_t thread_ = nullptr;
    bool pending_ = false;
    std::atomic<bool> held_{false};
    int prefetch_status_ = 0;
    uint32_t capture_tick_ = 0;
    uint32_t capture_started_ = 0;
    int capture_status_ = 0;
    Progress progress_{};
};
