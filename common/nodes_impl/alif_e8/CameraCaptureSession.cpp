// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "../c/CameraCaptureSession.hpp"
#include "board_nodes.h"

namespace {
constexpr uint32_t capture_request = 1U;
constexpr uint32_t capture_ready = 2U;
constexpr uint32_t capture_stop = 4U;
}

int CameraCaptureSession::init(std::byte* storage, uint32_t storageSize, uint32_t capture_timeout,
                               uint32_t prefetch_wait)
{
    if (pixels_) return ownership_error;
    if (!storage || reinterpret_cast<uintptr_t>(storage) % 32 ||
        storageSize < storageBytes(BOARD_CAMERA_BYTES) || !capture_timeout) return -811;
    const int status = camera_init();
    if (status) return status;
    auto* owner = this;
    std::memcpy(storage, &owner, sizeof(owner));
    image_ = storage + 32;
    pixels_ = reinterpret_cast<uint16_t*>(image_ + sizeof(buffer::ImageMetadata));
    capture_timeout_ = capture_timeout;
    prefetch_wait_ = prefetch_wait;
    progress_ = {};
    prefetch_status_ = 0;
    if (!prefetch_wait_) return 0;

    events_ = osEventFlagsNew(nullptr);
    if (!events_) {
        uninit();
        return -412;
    }
    osThreadAttr_t attributes{};
    attributes.name = "Camera capture";
    attributes.attr_bits = osThreadJoinable;
    attributes.priority = osPriorityAboveNormal;
    attributes.stack_size = 4096;
    thread_ = osThreadNew(worker, this, &attributes);
    if (thread_) return 0;
    uninit();
    return -413;
}

void CameraCaptureSession::uninit()
{
    if (thread_) {
        osEventFlagsSet(events_, capture_stop);
        osThreadJoin(thread_);
        thread_ = nullptr;
    }
    if (events_) {
        osEventFlagsDelete(events_);
        events_ = nullptr;
    }
    if (pixels_) camera_uninit();
    pixels_ = nullptr;
    image_ = nullptr;
    pending_ = false;
    held_ = false;
}

void CameraCaptureSession::worker(void* context)
{
    auto& session = *static_cast<CameraCaptureSession*>(context);
    for (;;) {
        const auto events = osEventFlagsWait(session.events_, capture_request | capture_stop,
                                             osFlagsWaitAny, osWaitForever);
        if (events & (osFlagsError | capture_stop)) return;
        session.capture();
        osEventFlagsSet(session.events_, capture_ready);
    }
}

void CameraCaptureSession::capture()
{
    capture_tick_ = osKernelGetTickCount();
    capture_started_ = osKernelGetSysTimerCount();
    capture_status_ = camera_capture(pixels_, capture_timeout_);
}

int CameraCaptureSession::request()
{
    if (osEventFlagsSet(events_, capture_request) & osFlagsError) return -414;
    pending_ = true;
    return 0;
}

int CameraCaptureSession::acquire(BufferPtr& frame)
{
    if (!pixels_) return progress_.status = -811;
    if (held_.load(std::memory_order_acquire)) return progress_.status = ownership_error;
    if (prefetch_status_) {
        progress_.status = prefetch_status_;
        prefetch_status_ = 0;
        return progress_.status;
    }
    if (thread_) {
        if (!pending_) {
            const int status = request();
            if (status) return progress_.status = status;
        }
        if (osEventFlagsWait(events_, capture_ready, osFlagsWaitAny, prefetch_wait_) & osFlagsError) {
            // A late capture may still be using the DMA buffer. Keep the request
            // pending so a retry waits for the same completion.
            return progress_.status = -415;
        }
        pending_ = false;
    } else {
        capture();
    }

    progress_.started = capture_started_;
    progress_.status = capture_status_;
    if (capture_status_) return capture_status_;
    if (!progress_.frames) progress_.first_tick = capture_tick_;
    // Publish the capture clock in milliseconds so downstream nodes can preserve it in SDS.
    const auto timeslot = static_cast<uint32_t>(uint64_t{capture_tick_} * 1000 / osKernelGetTickFreq());
    const buffer::ImageMetadata meta{BOARD_CAMERA_WIDTH, BOARD_CAMERA_HEIGHT, BOARD_CAMERA_WIDTH * 2,
                               ++progress_.frames, timeslot, capture_started_, capture_tick_, 0};
    std::memcpy(image_, &meta, sizeof(meta));
    held_.store(true, std::memory_order_release);
    frame = BufferPtr::create_with(uint32_t{sizeof(meta) + BOARD_CAMERA_BYTES},
                                   UniquePtr<std::byte>(image_, recycle));
    if (!frame) return progress_.status = CG_MEMORY_ALLOCATION_FAILURE;
    return 0;
}

void CameraCaptureSession::recycle(void* data)
{
    CameraCaptureSession* owner;
    std::memcpy(&owner, static_cast<std::byte*>(data) - 32, sizeof(owner));
    owner->prefetch_status_ = owner->thread_ ? owner->request() : 0;
    owner->held_.store(false, std::memory_order_release);
}
