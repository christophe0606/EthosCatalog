// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "nodes_impl/c/NodeSupport.hpp"
#include "EventQueue.hpp"
#include "DecoderCalls.hpp"
#include "stream_types.h"

class StatelessPredictor : public StreamNode {
public:
    static std::array<uint16_t, zipformer::selectorCount> selectors;
    explicit StatelessPredictor(const StatelessPredictorParams &) {}

    cg_status processEvent(int port, Event &&event) final {
        using namespace zipformer;
        if (port != 0 || !event.wellFormed<uint64_t>()) return CG_BUFFER_ERROR;
        if (event.event_id == selectors[joinSelector]) return CG_SUCCESS;
        if (event.event_id != selectors[predictSelector]) return CG_BUFFER_ERROR;
        auto &call = *reinterpret_cast<PredictorCall *>(static_cast<uintptr_t>(event.get<uint64_t>()));
        auto &stats = zipformer_demo_stats;
        ++stats.predictor_requests;
        const uint32_t first = static_cast<uint32_t>(call.context[0]);
        const uint32_t second = static_cast<uint32_t>(call.context[1]);
        if (first >= vocabulary || second >= vocabulary) {
            call.status = CG_BUFFER_ERROR;
            return CG_SUCCESS;
        }

        // The predictor is stateless and uses exactly these two token IDs.
        // Keep the two most recently used entries in each set across utterances.
        const uint32_t key = first * vocabulary + second + 1U;
        const unsigned set = (key * 2654435761U) >> (32U - setBits);
        for (unsigned way = 0; way < ways; ++way) {
            if (tags_[set][way] == key) {
                next_[set] = way ^ 1U;
                call.embedding = embeddings_[set][way].data();
                call.status = CG_SUCCESS;
                ++stats.predictor_cache_hits;
                return CG_SUCCESS;
            }
        }

        const unsigned way = next_[set];
        tags_[set][way] = 0;
        auto &embedding = embeddings_[set][way];
        call.status = predict(call.context, embedding.data());
        if (call.status == CG_SUCCESS) {
            tags_[set][way] = key;
            next_[set] = way ^ 1U;
            call.embedding = embedding.data();
        }
        return CG_SUCCESS;
    }

private:
    static constexpr unsigned setBits = 6;
    static constexpr unsigned sets = 1U << setBits;
    static constexpr unsigned ways = 2;
    using Embedding = std::array<float, zipformer::predictorWidth>;
    // The graph has one predictor node and one inference thread. Put the
    // fixed 256 KiB of cache data in SRAM1 instead of the stream heap.
    alignas(32) inline static Embedding embeddings_[sets][ways]
        __attribute__((section(".bss.zipformer_cpu")));
    uint32_t tags_[sets][ways]{};
    uint8_t next_[sets]{};
};
