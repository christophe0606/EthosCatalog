// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "EventQueue.hpp"
#include "../demo_state.hpp"

// Holds one replay frame and prepares one reflect-padded planar tile per request.
class SpanTiles final : public StreamNode {
public:
    enum Selector { picture, pictureEnd, pictureError, pictureDropped, nextTile, tile };
    static std::array<uint16_t, 6> selectors;

    SpanTiles(EventQueue *queue, const SpanTilesParams& params)
        : output_(queue), hardware_(params.hw_) {}
    cg_status init() final;
    void subscribe(int port, StreamNode& node, int dstPort) final {
        if (port == 0) output_.subscribe(node, dstPort);
    }
    cg_status processEvent(int port, Event&& event) final;

private:
    cg_status beginFrame(uint32_t timeslot, BufferPtr pixels);
    cg_status sendTile();
    cg_status processStatus(Event&& event);
    EventOutput output_;
    HardwareParams *hardware_;
    BufferPtr frame_;
    uint32_t timeslot_ = 0;
    uint32_t tileIndex_ = 0;
};
