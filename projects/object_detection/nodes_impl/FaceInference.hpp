// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "DetectionEvent.hpp"

extern "C" int detection_forward(void*, const int8_t*, int8_t*, int8_t*, uint32_t*);

class FaceInference : public StreamNode {
public:
    static constexpr uint32_t head0Bytes = 648;
    static constexpr uint32_t head1Bytes = 2592;

    /** @brief Bind the inference hardware and the pool for model outputs. */
    FaceInference(EventQueue* queue, const FaceInferenceParams& params)
        : output_(queue), hardware_(params.hw_), pool_(params.pool) {}

    cg_status init() final { return hardware_->module && pool_ ? CG_SUCCESS : CG_INIT_FAILURE; }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        record_camera_capture_stats();
        return buffer::receiveImage(std::move(event), IMAGE_FORMAT_GRAY_INT8,
                              [&](BufferPtr input) { return infer(input); });
    }

private:
    cg_status infer(const BufferPtr& input) {
        auto heads = stream_buffer::allocate(pool_, head0Bytes + head1Bytes);
        if (!heads) return CG_MEMORY_ALLOCATION_FAILURE;
        uint32_t sequence = 0;
        const auto status = buffer::readImage(input, IMAGE_FORMAT_GRAY_INT8, [&](const buffer::ImageMetadata& meta, const std::byte* pixels) {
            if (meta.width != 192 || meta.height != 192 || meta.stride != 192) return CG_BUFFER_ERROR;
            sequence = meta.sequence;
            auto& stats = *hardware_->stats;
            ++stats.cropped;
            ++stats.grayscaled;
            ++stats.preprocessed;
            return buffer::writeBuffer(heads, [&](std::byte* bytes, uint32_t) {
                uint32_t ticks;
                auto* output = reinterpret_cast<int8_t*>(bytes);
                const int error = detection_forward(hardware_->module, reinterpret_cast<const int8_t*>(pixels),
                                                    output, output + head0Bytes, &ticks);
                if (error) return static_cast<cg_status>(error);
                ++stats.inferences;
                if (ticks > stats.forward_ticks_max) stats.forward_ticks_max = ticks;
                return CG_SUCCESS;
            });
        });
        return status == CG_SUCCESS ? output_.post(kValue, sequence, std::move(heads)) : status;
    }

    buffer::Output output_;
    HardwareParams *hardware_;
    osMemoryPoolId_t pool_;
};
