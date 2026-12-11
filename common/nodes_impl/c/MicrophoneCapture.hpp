// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"

/** @brief Bind a board's mono PCM capture to CMSIS Stream. */
struct MicrophoneInput {
    int (*start)() = nullptr;
    int (*read)(int16_t*) = nullptr;
    size_t blockSamples = 0;
    /** Stop capture and discard queued hardware samples before the next start. */
    void (*stop)() = nullptr;
};

/** @brief Reblock microphone input without copying complete hardware blocks. */
template<int outputSamples>
class MicrophoneCapture {
public:
    explicit MicrophoneCapture(MicrophoneInput input) : input_(input) {}
    ~MicrophoneCapture() { stop(); }

    cg_status init() {
        static_assert(outputSamples > 0);
        if (!input_.start || !input_.read || !input_.blockSamples) return CG_INIT_FAILURE;
        offset_ = input_.blockSamples;
        if (outputSamples % input_.blockSamples) {
            capture_.reset(new (std::nothrow) int16_t[input_.blockSamples]);
            if (!capture_) return CG_MEMORY_ALLOCATION_FAILURE;
        }
        return CG_SUCCESS;
    }

    int read(int16_t* out) {
        if (!started_) {
            const int status = input_.start();
            if (status != CG_SUCCESS) return status;
            started_ = true;
        }
        size_t remaining = outputSamples;
        while (remaining) {
            if (offset_ == input_.blockSamples) {
                if (remaining >= input_.blockSamples) {
                    const int status = input_.read(out);
                    if (status != CG_SUCCESS) return status;
                    out += input_.blockSamples;
                    remaining -= input_.blockSamples;
                    continue;
                }
                const int status = input_.read(capture_.get());
                if (status != CG_SUCCESS) return status;
                offset_ = 0;
            }
            const auto count = std::min(remaining, input_.blockSamples - offset_);
            std::memcpy(out, capture_.get() + offset_, count * sizeof(*out));
            out += count;
            offset_ += count;
            remaining -= count;
        }
        return CG_SUCCESS;
    }

    /** @brief Release the peripheral and flush any partial block between runs. */
    void stop() {
        if (started_ && input_.stop) input_.stop();
        started_ = false;
        offset_ = input_.blockSamples;
    }

private:
    const MicrophoneInput input_;
    std::unique_ptr<int16_t[]> capture_;
    size_t offset_ = 0;
    bool started_ = false;
};
