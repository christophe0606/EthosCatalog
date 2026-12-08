// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "nodes_impl/c/NodeSupport.hpp"
#include "EventQueue.hpp"
#include "DecoderCalls.hpp"

class TransducerJoiner : public StreamNode {
public:
    static std::array<uint16_t, zipformer::selectorCount> selectors;
    explicit TransducerJoiner(const TransducerJoinerParams &) {}

    cg_status processEvent(int port, Event &&event) final {
        using namespace zipformer;
        if (port != 0 || !event.wellFormed<uint64_t>()) return CG_BUFFER_ERROR;
        if (event.event_id == selectors[predictSelector]) return CG_SUCCESS;
        if (event.event_id != selectors[joinSelector]) return CG_BUFFER_ERROR;
        auto &call = *reinterpret_cast<JoinerCall *>(static_cast<uintptr_t>(event.get<uint64_t>()));
        call.status = join(call.frame, call.embedding, scores_.data());
        call.scores = scores_.data();
        return CG_SUCCESS;
    }

private:
    std::array<float, zipformer::vocabulary> scores_;
};
