// Copyright (c) 2022 Arm Limited. All rights reserved.
// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "DetectionTypes.h"
#ifdef __cplusplus
extern "C" {
#endif
// Stable descending score order, suppress IoU > threshold before any clipping.
// Scores must be positive; finite boxes with nonnegative widths/heights are
// supported, including zero-area boxes (IoU zero). Caller supplies disjoint
// work/output arrays of capacity boxes. Input may alias work; never output.
int scored_box_nms(const ScoredBox *input,uint32_t count,float threshold,
                   ScoredBox *work,ScoredBox *output,uint32_t capacity,uint32_t *output_count);
#ifdef __cplusplus
}
#ifndef CMSIS_STREAM_C_ONLY
#include "DetectionEvent.hpp"

class NonMaximumSuppression : public StreamNode {
public:
    /** @brief Bind the output pool and suppression settings supplied by the application. */
    NonMaximumSuppression(EventQueue* queue, const NonMaximumSuppressionParams& params)
        : output_(queue), pool_(params.pool), capacity_(params.max_boxes), threshold_(params.iou_threshold) {}

    cg_status init() final {
        return pool_ && capacity_ > 0 && uint64_t(capacity_) * sizeof(ScoredBox) <= INT32_MAX &&
            threshold_ >= 0 && threshold_ <= 1 ? CG_SUCCESS : CG_INIT_FAILURE;
    }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        uint32_t count = 0, sequence = 0;
        BufferPtr result;
        const auto status = detection::receiveBoxes(std::move(event),
            [&](uint32_t seq, uint32_t size, const ScoredBox* boxes) {
                if (size > uint32_t(capacity_)) return CG_BUFFER_ERROR;
                sequence = seq;
                const uint32_t bytes = uint32_t(capacity_) * sizeof(ScoredBox);
                auto work = stream_buffer::allocate(pool_, bytes);
                result = stream_buffer::allocate(pool_, bytes);
                if (!work || !result) return CG_MEMORY_ALLOCATION_FAILURE;
                return buffer::writeBuffer(work, [&](std::byte* scratch, uint32_t) {
                    return buffer::writeBuffer(result, [&](std::byte* output, uint32_t) {
                        return scored_box_nms(boxes, size, threshold_, reinterpret_cast<ScoredBox*>(scratch),
                            reinterpret_cast<ScoredBox*>(output), capacity_, &count) ? CG_BUFFER_ERROR : CG_SUCCESS;
                    });
                });
            });
        return status == CG_SUCCESS ? output_.post(kValue, sequence, count, std::move(result)) : status;
    }

private:
    buffer::Output output_;
    osMemoryPoolId_t pool_;
    int32_t capacity_;
    float threshold_;
};
#endif
#endif
