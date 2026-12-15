// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "DetectionEvent.hpp"
#include "retinaface_model.hpp"

class Inference : public StreamNode {
public:
    /** @brief Bind the inference hardware and its work and output pool. */
    Inference(EventQueue* queue, const InferenceParams& params)
        : output_(queue), hardware_(params.hw_), pool_(params.pool) {}

    cg_status init() final { return pool_ ? CG_SUCCESS : CG_INIT_FAILURE; }
    void subscribe(int, StreamNode& dst, int port) final { output_.subscribe(dst, port); }

    cg_status processEvent(int port, Event&& event) final {
        if (port != 0) return CG_BUFFER_ERROR;
        return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB565,
                              [&](BufferPtr frame) { return infer(frame); });
    }

private:
    cg_status infer(const BufferPtr& frame) {
        uint32_t sequence = 0;
        const auto prepared = buffer::readImage(frame, IMAGE_FORMAT_RGB565,
            [&](const buffer::ImageMetadata& meta, const std::byte* pixels) {
                if (meta.width != RETINAFACE_EDGE || meta.height != RETINAFACE_EDGE ||
                    meta.stride != RETINAFACE_EDGE * 2) return CG_BUFFER_ERROR;
                sequence = meta.sequence;
                retinaface_prepare_input(hardware_->model, reinterpret_cast<const uint16_t*>(pixels), hardware_->input);
                return CG_SUCCESS;
            });
        if (prepared != CG_SUCCESS) return prepared;

        RetinaFaceHead heads[RETINAFACE_HEAD_COUNT];
        const auto started = osKernelGetSysTimerCount();
        const int error = retinaface_forward(hardware_->model, hardware_->input, heads);
        if (error) return static_cast<cg_status>(error);
        const auto elapsed = osKernelGetSysTimerCount() - started;
        auto& stats = *hardware_->stats;
        ++stats.inferred;
        if (elapsed > stats.max_inference_ticks) stats.max_inference_ticks = elapsed;

        // The network heads borrow the ExecuTorch arena. Decode them here and
        // exchange only the pool-backed boxes with the other nodes.
        constexpr uint32_t bytes = RETINAFACE_MAX_BOXES * sizeof(ScoredBox);
        auto work = stream_buffer::allocate(pool_, bytes);
        auto boxes = stream_buffer::allocate(pool_, bytes);
        if (!work || !boxes) return CG_MEMORY_ALLOCATION_FAILURE;
        uint32_t count = 0;
        const auto decoded = buffer::writeBuffer(work, [&](std::byte* scratch, uint32_t) {
            return buffer::writeBuffer(boxes, [&](std::byte* output, uint32_t) {
                count = retinaface_decode(heads, reinterpret_cast<ScoredBox*>(scratch),
                                          reinterpret_cast<ScoredBox*>(output));
                return CG_SUCCESS;
            });
        });
        return decoded == CG_SUCCESS ? output_.post(kValue, sequence, count, std::move(boxes)) : decoded;
    }

    buffer::Output output_;
    HardwareParams *hardware_;
    osMemoryPoolId_t pool_;
};
