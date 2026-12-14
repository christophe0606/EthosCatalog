// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"

class ImageFrameClock : public StreamNode, public ContextSwitch {
public:
    explicit ImageFrameClock(EventQueue* queue) : capture_(queue) {}

    void subscribe(int, StreamNode& dst, int port) final { capture_.subscribe(dst, port); }
    int pause() final { return CG_SUCCESS; }
    int resume() final { return capture_.post(kDo); }
    cg_status processEvent(int port, Event&& event) final {
        return port == 0 && event.event_id == kDo ? capture_.post(kDo) : CG_BUFFER_ERROR;
    }

private:
    buffer::Output capture_;
};
