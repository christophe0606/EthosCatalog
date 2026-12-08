// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "nodes_impl/c/NodeSupport.hpp"
#include "EventQueue.hpp"
#include "cmsis_os2.h"
#include "DecoderCalls.hpp"
#include "kernels/best_token.hpp"

class TransducerDecoder : public StreamNode {
public:
    static std::array<uint16_t, zipformer::selectorCount> selectors;
    TransducerDecoder(EventQueue *queue, const TransducerDecoderParams &)
        : tokens_(queue), complete_(queue), models_(queue) {}

    void subscribe(int port, StreamNode &dst, int dstPort) final {
        if (port == 0) tokens_.subscribe(dst, dstPort);
        else if (port == 1) complete_.subscribe(dst, dstPort);
        else if (port == 2) models_.subscribe(dst, dstPort);
    }

    cg_status processEvent(int port, Event &&event) final {
        using namespace zipformer;
        if (port != 0 || event.event_id != selectors[zipformer::encodedSelector] ||
            !event.wellFormed<uint64_t>()) return CG_BUFFER_ERROR;
        const auto &window = *reinterpret_cast<const EncodedWindow *>(static_cast<uintptr_t>(event.get<uint64_t>()));
        if (const int result = decode(window)) return static_cast<cg_status>(result);
        auto &stats = zipformer_demo_stats;
        const uint32_t now = osKernelGetSysTimerCount();
        const uint32_t ticks = now - window.started;
        stats.processing_ticks += ticks;
        if (ticks > stats.processing_max_ticks) stats.processing_max_ticks = ticks;
        if (ticks > (stats.timer_hz / 25U) * 8U) ++stats.processing_deadline_misses;
        const uint32_t latency = now - window.readyTick;
        if (latency > stats.latency_max_ticks) stats.latency_max_ticks = latency;
        ++stats.completed;
        return complete_.sendAsync(kNormalPriority, selectors[completeSelector]) ? CG_SUCCESS : CG_BUFFER_ERROR;
    }

private:
    int renewPrediction() {
        zipformer::PredictorCall call{context_.data()};
        models_.sendSync(kNormalPriority, selectors[zipformer::predictSelector],
                         uint64_t(reinterpret_cast<uintptr_t>(&call)));
        prediction_ = call.embedding;
        return call.status;
    }

    int decode(const zipformer::EncodedWindow &window) {
        using namespace zipformer;
        if (window.epoch != epoch_) {
            context_.fill(0);
            const int status = renewPrediction();
            if (status) return status;
            epoch_ = window.epoch;
        }
        batch_.count = 0;
        batch_.readyTick = window.readyTick;
        for (unsigned frame = 0; frame < encoderFrames; ++frame) {
            JoinerCall call{window.frames.data() + frame * encoderWidth, prediction_};
            models_.sendSync(kNormalPriority, selectors[joinSelector], uint64_t(reinterpret_cast<uintptr_t>(&call)));
            if (call.status) return call.status;
            const auto token = static_cast<uint32_t>(bestToken<vocabulary>(call.scores));
            if (!token) continue;
            batch_.tokens[batch_.count++] = static_cast<uint16_t>(token);
            context_[0] = context_[1];
            context_[1] = static_cast<int32_t>(token);
            const int predictionStatus = renewPrediction();
            if (predictionStatus) return predictionStatus;
            zipformer_demo_stats.last_token = token;
            zipformer_demo_stats.token_signature = (zipformer_demo_stats.token_signature ^ token) * 16777619U;
        }
        if (batch_.count && !tokens_.sendAsync(kNormalPriority, selectors[tokensSelector],
                    uint64_t(reinterpret_cast<uintptr_t>(&batch_))))
            return CG_BUFFER_ERROR;
        zipformer_demo_stats.total_tokens += batch_.count;
        return CG_SUCCESS;
    }

    EventOutput tokens_, complete_, models_;
    std::array<int32_t, zipformer::predictorContext> context_{};
    const float *prediction_ = nullptr;
    zipformer::TokenBatch batch_;
    uint32_t epoch_ = UINT32_MAX;
};
