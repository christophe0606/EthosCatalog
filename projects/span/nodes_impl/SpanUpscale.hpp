// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "EventQueue.hpp"
#include "../demo_state.hpp"

class SpanUpscale final : public StreamNode {
public:
    enum Selector { tile, tileResult };
    static std::array<uint16_t, 2> selectors;

    SpanUpscale(EventQueue *queue, const SpanUpscaleParams& params)
        : hardware_(params.hw_), output_(queue) {}
    cg_status init() final;
    cg_status processEvent(int port, Event&& event) final;
    void subscribe(int port, StreamNode& node, int destination) final {
        if (!port) output_.subscribe(node, destination);
    }

private:
    cg_status upscale(uint32_t timeslot, uint32_t tileIndex, BufferPtr input);
    HardwareParams *hardware_;
    EventOutput output_;
};
