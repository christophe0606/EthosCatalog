// SPDX-License-Identifier: Apache-2.0
// Compiled through the pack's RTE/CMSIS/stream_init.cpp configuration shim.
#include "app_config.hpp"
#include "scheduler_app.h"
#include "stream_event_queue.hpp"
#include "stream_runtime_init.hpp"
#include "stream_init.hpp"

#include <algorithm>
#include <atomic>
#include <iterator>

using namespace arm_cmsis_stream;

namespace {
constexpr uint32_t graph_finished = 1U;

class AppEventQueue final : public CMSISEventQueue {
public:
    AppEventQueue()
        : CMSISEventQueue(CMSISSTREAM_EVT_LOW_PRIORITY, CMSISSTREAM_EVT_NORMAL_PRIORITY,
                          CMSISSTREAM_EVT_HIGH_PRIORITY) {}

    ~AppEventQueue() override
    {
        // The pack destructor releases the priority buffers.
        if (cg_eventEvent) osEventFlagsDelete(cg_eventEvent);
    }

    bool ready() const
    {
        return cg_eventEvent && std::all_of(std::begin(queue), std::end(queue),
                                           [](const auto* buffer) { return buffer != nullptr; });
    }
};

struct Completion {
    osThreadId_t supervisor;
    std::atomic<int> error{CG_SUCCESS};
};

bool application_handler(int, void *data, Event&& event)
{
    auto& completion = *static_cast<Completion*>(data);
    if (event.event_id == kError && event.wellFormed<int32_t, int32_t, int32_t>()) {
        event.apply<int32_t, int32_t, int32_t>([&](int32_t, int32_t error, int32_t) {
            int expected = CG_SUCCESS;
            completion.error.compare_exchange_strong(expected, error);
        });
    } else if (event.event_id != kStopGraph) {
        return false;
    }
    // This runs on a runtime thread. Let the application thread join it and
    // release the graph after the handler returns.
    osThreadFlagsSet(completion.supervisor, graph_finished);
    return true;
}

void *get_node_by_id(int32_t id)
{
    return get_scheduler_app_node(id);
}

int run_scheduler(const HardwareParams& hardware)
{
    AppEventQueue events;
    if (!events.ready()) return CG_MEMORY_ALLOCATION_FAILURE;

    app_params_set_hardware(&hardware);
    int error = init_scheduler_app(&events, &appParams);
    if (error == CG_SUCCESS) {
        Completion completion{osThreadGetId()};
        EventQueue::setHandler(&completion, application_handler);
        stream_execution_context_t context{
            scheduler_app, reset_fifos_scheduler_app, nullptr, nullptr, get_node_by_id,
            &events, STREAM_APP_NB_IDENTIFIED_NODES, STREAM_APP_SCHED_LEN
        };
        reset_fifos_scheduler_app(1);
        if (stream_start_threads(&context)) {
            const uint32_t flags = osThreadFlagsWait(graph_finished, osFlagsWaitAny, osWaitForever);
            stream_stop_threads();
            error = (flags & osFlagsError) ? CG_OS_ERROR : completion.error.load();
        } else {
            error = CG_OS_ERROR;
        }
        EventQueue::setHandler(nullptr, nullptr);
    }

    events.clear();
    free_scheduler_app();
    const HardwareParams empty{};
    app_params_set_hardware(&empty);
    return error;
}
} // namespace

int stream_run_app(const HardwareParams& hardware)
{
    int error = CG_MEMORY_ALLOCATION_FAILURE;
    if (stream_init_memory() == 0 && cg_streamEvent && cg_streamReplyEvent)
        error = run_scheduler(hardware);
    stream_free_memory();
    return error;
}
