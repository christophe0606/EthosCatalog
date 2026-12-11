// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsEndpoint.hpp"
#include "ImageEvent.hpp"
#include <atomic>

class SdsSession;

enum class SdsPictureOverflowPolicy { Fail, Skip };

struct SdsPictureSourceParams {
    // The application owns the pool and keeps it alive until all BufferPtrs are released.
    static constexpr uint32_t poolBlockBytes(uint32_t pictureBytes, ImageFormat format = IMAGE_FORMAT_UNSPECIFIED) {
        return stream_buffer::blockBytes(pictureBytes + (format == IMAGE_FORMAT_UNSPECIFIED ? 0 : sizeof(image::Metadata)));
    }

    sdsId_t stream = nullptr;
    osMemoryPoolId_t pool = nullptr;
    uint32_t pictureBytes = 0;
    uint32_t timeoutTicks = 0;
    uint32_t framesPerSecond = 0;  // With maxGapMs zero, checks the interval at this rate if nonzero.
    SdsPictureOverflowPolicy overflowPolicy = SdsPictureOverflowPolicy::Fail;
    // Optional application-owned stream slot. Change it only with the graph parked.
    const sdsId_t* streamHandle = nullptr;
    const std::atomic<bool>* stopRequested = nullptr;
    // A status consumer on another worker owns handling the read failure.
    bool statusHandlesErrors = false;
    // A specified format publishes image events. Legacy callers retain the
    // picture(timeslot, BufferPtr) event and pixel-only buffer layout.
    ImageFormat format = IMAGE_FORMAT_UNSPECIFIED;
    uint32_t width = 0;
    uint32_t height = 0;
    /** Pace reads by recorded timeslots, capping each delay. Zero only validates timeslots. */
    uint32_t maxGapMs = 0;
};

struct SdsPictureSinkParams {
    sdsId_t stream = nullptr;
    uint32_t pictureBytes = 0;
    uint32_t timeoutTicks = 0;
    // Optional session. Playback routes payloads to the selected recorder.
    // A record-only session supplies a handle only while recording is active.
    SdsSession* session = nullptr;
    size_t recorderIndex = 0;
    /** Image format expected on the input event. */
    ImageFormat format = IMAGE_FORMAT_UNSPECIFIED;
    /** Use the source timeslot for typed live images instead of timing from the first recorded frame. */
    bool preserveSourceTimeslot = false;
};
