// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "EventQueue.hpp"
#include "../demo_state.hpp"

// Accumulates the few pending rows shared by adjacent model tiles.
class SpanStitch final : public StreamNode {
public:
    enum Selector { tileResult, picture, nextTile };
    static std::array<uint16_t, 3> selectors;

    SpanStitch(EventQueue *queue, const SpanStitchParams& params)
        : picture_(queue), nextTile_(queue), hardware_(params.hw_) {}
    cg_status init() final;
    void subscribe(int port, StreamNode& node, int dstPort) final {
        if (port == 0) picture_.subscribe(node, dstPort);
        if (port == 1) nextTile_.subscribe(node, dstPort);
    }
    cg_status processEvent(int port, Event&& event) final;

private:
    cg_status addTile(uint32_t timeslot, uint32_t tileIndex, BufferPtr tile);
    EventOutput picture_;
    EventOutput nextTile_;
    HardwareParams *hardware_;
    span::TileStitcher stitcher_;
    UniquePtr<std::byte> frame_;
    uint32_t timeslot_ = 0;
    uint32_t nextIndex_ = 0;
};
