// Copyright (c) 2022 Arm Limited. All rights reserved.
// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "stream_types.h"
#define FACE_MAX_CANDIDATES 540
#ifdef __cplusplus
extern "C" {
#endif
uint32_t face_decode(const int8_t *head0,const int8_t *head1,FaceBox *workspace,FaceBox *out);
uint32_t face_decode_candidates(const int8_t *head0,const int8_t *head1,FaceBox *out);
#ifdef __cplusplus
}
#ifndef DETECTION_HOST_TEST
#include "DetectionEvent.hpp"
#include "FaceInference.hpp"

class FaceDecode : public StreamNode {
public:
    /** @brief Bind the statistics and pool used for decoded boxes. */
    FaceDecode(EventQueue* queue, const FaceDecodeParams& params)
        : output_(queue), stats_(params.hw_->stats), pool_(params.pool) {}

    cg_status init() final { return stats_ && pool_ ? CG_SUCCESS : CG_INIT_FAILURE; }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0 || event.event_id != kValue || !event.wellFormed<uint32_t, BufferPtr>())
            return CG_BUFFER_ERROR;
        return event.apply<uint32_t, BufferPtr>([&](uint32_t sequence, BufferPtr heads) {
            auto result = stream_buffer::allocate(pool_, FACE_MAX_CANDIDATES * sizeof(FaceBox));
            if (!result) return CG_MEMORY_ALLOCATION_FAILURE;
            uint32_t count = 0;
            const auto status = buffer::readBuffer(heads, [&](const std::byte* bytes, uint32_t size) {
                if (size != FaceInference::head0Bytes + FaceInference::head1Bytes) return CG_BUFFER_ERROR;
                const auto* head = reinterpret_cast<const int8_t*>(bytes);
                return buffer::writeBuffer(result, [&](std::byte* output, uint32_t) {
                    count = face_decode_candidates(head, head + FaceInference::head0Bytes,
                                                   reinterpret_cast<FaceBox*>(output));
                    ++stats_->decoded;
                    return CG_SUCCESS;
                });
            });
            return status == CG_SUCCESS ? output_.post(kValue, sequence, count, std::move(result)) : status;
        });
    }

private:
    buffer::Output output_;
    StreamStats* stats_;
    osMemoryPoolId_t pool_;
};
#endif
#endif
