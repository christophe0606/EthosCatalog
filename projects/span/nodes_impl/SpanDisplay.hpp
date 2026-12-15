// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "../demo_state.hpp"

class SpanDisplay final : public StreamNode {
public:
    enum Selector { picture };
    static std::array<uint16_t, 1> selectors;

    explicit SpanDisplay(const SpanDisplayParams& params) : hardware_(params.hw_) {}
    cg_status init() final;
    cg_status processEvent(int port, Event&& event) final;
    static int startup(SpanLcd& lcd, const float *planar);

private:
    cg_status display(uint32_t timeslot, BufferPtr pixels);
    HardwareParams *hardware_;
};
