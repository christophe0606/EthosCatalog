// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "span_app_config.hpp"
#include "demo_state.hpp"
#include "scheduler_app.h"
#include "stream_event_queue.hpp"
#include "stream_init.hpp"
#include "stream_runtime_init.hpp"

#include <algorithm>
#include <iterator>
#include <new>

using arm_cmsis_stream::Event;
using arm_cmsis_stream::EventQueue;
using arm_cmsis_stream::LocalDestination;
using arm_cmsis_stream::StreamNode;

namespace {
class PictureEventQueue final : public CMSISEventQueue {
public:
    PictureEventQueue()
        : CMSISEventQueue(CMSISSTREAM_EVT_LOW_PRIORITY, CMSISSTREAM_EVT_NORMAL_PRIORITY,
                          CMSISSTREAM_EVT_HIGH_PRIORITY) {}

    ~PictureEventQueue() override {
        if (cg_eventEvent) osEventFlagsDelete(cg_eventEvent);
    }

    bool ready() const {
        return cg_eventEvent && std::all_of(std::begin(queue), std::end(queue),
                                            [](const auto *buffer) { return buffer != nullptr; });
    }
};

PictureEventQueue *eventQueue;
stream_execution_context_t context;

void *getNodeById(int32_t id) { return get_scheduler_app_node(id); }

bool handleEvent(int, void *data, Event&& event) {
    if (event.event_id == kError && event.wellFormed<int32_t, int32_t, int32_t>()) {
        auto *playback = static_cast<SpanPlayback *>(data);
        event.apply<int32_t, int32_t, int32_t>([&](int32_t, int32_t status, int32_t) {
            playback->fail(status);
        });
        return true;
    }
    return event.event_id == kStopGraph;
}

void freeGraph() {
    EventQueue::setHandler(nullptr, nullptr);
    if (eventQueue) eventQueue->clear();
    free_scheduler_app();
    app_params_set_hardware(nullptr);
    delete eventQueue;
    eventQueue = nullptr;
    stream_free_memory();
}
}

int span_stream_start(HardwareParams& hardware) {
    if (stream_init_memory() != 0 || !cg_streamEvent || !cg_streamReplyEvent) {
        stream_free_memory();
        return CG_MEMORY_ALLOCATION_FAILURE;
    }
    eventQueue = new (std::nothrow) PictureEventQueue;
    if (!eventQueue || !eventQueue->ready()) {
        delete eventQueue;
        eventQueue = nullptr;
        stream_free_memory();
        return CG_MEMORY_ALLOCATION_FAILURE;
    }
    app_params_set_hardware(&hardware);
    const int result = init_scheduler_app(eventQueue, &appParams);
    if (result != CG_SUCCESS) {
        freeGraph();
        return result;
    }
    EventQueue::setHandler(hardware.playback, handleEvent);
    context = {scheduler_app, reset_fifos_scheduler_app, nullptr, nullptr, getNodeById,
               eventQueue, STREAM_APP_NB_IDENTIFIED_NODES, STREAM_APP_SCHED_LEN};
    eventQueue->resume();
    if (!stream_start_threads(&context)) {
        freeGraph();
        return CG_OS_ERROR;
    }
    return CG_SUCCESS;
}

bool span_stream_request_picture() {
    auto *node = static_cast<StreamNode *>(get_scheduler_app_node(STREAM_APP_REPLAY_ID)->obj);
    return static_cast<EventQueue *>(eventQueue)->push(LocalDestination{node, 0}, Event(kDo, kNormalPriority));
}

void span_stream_stop() {
    stream_stop_threads();
    freeGraph();
}
