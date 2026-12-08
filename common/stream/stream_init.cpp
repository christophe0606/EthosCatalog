// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

#include "cmsis_os2.h"
#include "stream_init.hpp"
#include "StreamRunState.hpp"
#include "cstream_node.h"
#include "stream_event_queue.hpp"
#include "stream_rtos_events.h"
#include <atomic>
#include <new>

using namespace arm_cmsis_stream;

namespace {
// The pack's queue destructor frees its message buffers. Own the RTOS wake
// flag as well so applications can release and create queues repeatedly.
class ApplicationEventQueue final : public CMSISEventQueue {
public:
    ApplicationEventQueue()
        : CMSISEventQueue(CMSISSTREAM_EVT_LOW_PRIORITY, CMSISSTREAM_EVT_NORMAL_PRIORITY,
                          CMSISSTREAM_EVT_HIGH_PRIORITY) {}

    ~ApplicationEventQueue() override {
        if (cg_eventEvent) osEventFlagsDelete(cg_eventEvent);
    }

    bool ready() const {
        if (!cg_eventEvent) return false;
        for (auto* buffer : queue) {
            if (!buffer) return false;
        }
        return true;
    }
};

const StreamApplication* application;
stream_execution_context_t context;
osSemaphoreId_t resumeReady;
osSemaphoreId_t runChanged;
std::atomic<bool> finished;
std::atomic<int> runtimeError;
int schedulerResult;
int drainResult;
bool memoryInitialized;
bool schedulerInitialized;
bool threadsStarted;
bool parked;

uint32_t timeoutTicks(uint32_t milliseconds)
{
    return (uint64_t{milliseconds} * osKernelGetTickFreq() + 999) / 1000;
}

template<typename Operation>
void forEachNode(const stream_execution_context_t* graph, Operation operation)
{
    for (uint32_t id = 0; id < graph->nb_identified_nodes; ++id) {
        auto* node = static_cast<CStreamNode*>(graph->get_node_by_id(id));
        if (node && node->obj) operation(*node);
    }
}

void reportError(int error)
{
    if (error == CG_SUCCESS) return;
    int expected = CG_SUCCESS;
    runtimeError.compare_exchange_strong(expected, error);
    osSemaphoreRelease(runChanged);
}

void pause_scheduler_app(const stream_execution_context_t* graph)
{
    forEachNode(graph, [](const CStreamNode& node) {
        if (node.context_switch_intf) reportError(node.context_switch_intf->pause(node.obj));
    });
}

void resume_scheduler_app(const stream_execution_context_t* graph)
{
    forEachNode(graph, [](const CStreamNode& node) {
        if (node.context_switch_intf) reportError(node.context_switch_intf->resume(node.obj));
    });
}

bool application_handler(int, void*, Event&& event)
{
    if (event.event_id == kError && event.wellFormed<int32_t, int32_t, int32_t>()) {
        event.apply<int32_t, int32_t, int32_t>([](int32_t, int32_t error, int32_t) { reportError(error); });
        return true;
    }
    if (event.event_id == kStopGraph) {
        if (context.scheduler_length == 0) {
            finished.store(true, std::memory_order_release);
        }
        osSemaphoreRelease(runChanged);
        return true;
    }
    CMSISSTREAM_LOG_DBG("Application handler received event %lu\n", static_cast<unsigned long>(event.event_id));
    return true;
}

int drainOutputs()
{
    int result = CG_SUCCESS;
    for (auto operation : {&DrainInterface::begin, &DrainInterface::wait}) {
        forEachNode(&context, [&](const CStreamNode& node) {
            if (!node.drain_intf) return;
            const int status = (node.drain_intf->*operation)(node.obj);
            if (result == CG_SUCCESS) result = status;
        });
    }
    return result;
}

uint32_t runScheduler(int* error)
{
    if (context.scheduler_length == 0) return application->scheduler(error);

    // The RTOS acknowledges dataflow resume before waking the event thread.
    // Wait for both acknowledgements before a finite source can reach EOF.
    uint32_t iterations = 0;
    if (osSemaphoreAcquire(resumeReady, timeoutTicks(1000)) == osOK) {
        iterations = application->scheduler(error);
    } else {
        *error = CG_RESUME_FAILURE;
    }
    const auto* run = application->run;
    if (*error == CG_STOP_SCHEDULER && run && run->endOfInput && !run->stopRequested.load()) {
        drainResult = drainOutputs();
    }
    schedulerResult = *error;
    finished.store(true, std::memory_order_release);
    osSemaphoreRelease(runChanged);
    return iterations;
}

void resetApplication()
{
    while (osSemaphoreAcquire(runChanged, 0) == osOK) {}
    runtimeError.store(CG_SUCCESS);
    finished.store(false);
    schedulerResult = CG_STOP_SCHEDULER; // Also used by event-only applications.
    drainResult = CG_SUCCESS;
    if (auto* run = application->run) {
        run->stopRequested.store(false);
        run->finishRequested.store(false);
        run->endOfInput = false;
    }
    forEachNode(&context, [](const CStreamNode& node) {
        if (node.state_reset_intf) node.state_reset_intf->reset(node.obj);
    });
}
}

int stream_configure_and_start(const StreamApplication& app)
{
    if (application || !app.init || !app.free || !app.scheduler || !app.resetFifos ||
        (app.identifiedNodes && !app.getNode)) return CG_INIT_FAILURE;
    application = &app;

    // Allocate runtime memory and the application's queue before constructing nodes.
    memoryInitialized = true;
    if (stream_init_memory() != 0) {
        stream_free_all();
        return CG_MEMORY_ALLOCATION_FAILURE;
    }
    auto* allocation = new (std::nothrow) ApplicationEventQueue;
    EventQueue* const queue = allocation;
    context.evtQueue = queue;
    runChanged = osSemaphoreNew(1, 0, nullptr);
    resumeReady = osSemaphoreNew(1, 0, nullptr);
    if (!allocation || !allocation->ready() || !runChanged || !resumeReady) {
        stream_free_all();
        return CG_MEMORY_ALLOCATION_FAILURE;
    }
    schedulerInitialized = true; // The generated free function handles partial init.
    const int status = app.init(queue);
    if (status != CG_SUCCESS) {
        stream_free_all();
        return status;
    }
    context = stream_execution_context_t{runScheduler, app.resetFifos, pause_scheduler_app,
                                         resume_scheduler_app, app.getNode, queue,
                                         app.identifiedNodes, app.scheduleLength};
    EventQueue::setHandler(nullptr, application_handler);
    resetApplication();
    queue->resume();
    resume_scheduler_app(&context);
    if (const int error = runtimeError.load(); error != CG_SUCCESS) {
        stream_free_all();
        return error;
    }
    if (app.scheduleLength) osSemaphoreRelease(resumeReady);
    threadsStarted = stream_start_threads(&context);
    if (threadsStarted) return CG_SUCCESS;
    stream_free_all();
    return CG_OS_ERROR;
}

void stream_request_pause()
{
    if (!application || !runChanged) return;
    if (context.scheduler_length == 0) {
        finished.store(true, std::memory_order_release);
        osSemaphoreRelease(runChanged);
    } else if (application->run) {
        application->run->stopRequested.store(true);
    } else {
        osEventFlagsSet(cg_streamEvent, STREAM_DONE_EVENT);
    }
}

bool stream_request_finish()
{
    if (!application || !context.scheduler_length || !application->run) return false;
    application->run->finishRequested.store(true);
    return true;
}

bool stream_app_finished()
{
    return finished.load(std::memory_order_acquire) || runtimeError.load() != CG_SUCCESS;
}

int stream_wait_for_app()
{
    if (!application) return CG_INIT_FAILURE;
    while (!stream_app_finished()) {
        if (osSemaphoreAcquire(runChanged, osWaitForever) != osOK) return CG_OS_ERROR;
    }
    if (const int error = runtimeError.load(); error != CG_SUCCESS) return error;

    // An event failure pauses the queue before requesting a dataflow pause.
    // The event worker reports the error after the dataflow worker acknowledges
    // that pause, then acknowledges its own pause.
    if (schedulerResult == CG_PAUSED_SCHEDULER && context.evtQueue->mustPause()) {
        const uint32_t flags = osEventFlagsWait(cg_streamReplyEvent, EVENT_PAUSED_EVENT,
                                                osFlagsWaitAny, timeoutTicks(1000));
        if (const int error = runtimeError.load(); error != CG_SUCCESS) return error;
        if ((flags & osFlagsError) || !(flags & EVENT_PAUSED_EVENT)) return CG_OS_ERROR;
    }
    if (schedulerResult != CG_STOP_SCHEDULER) return schedulerResult;
    if (parked) return drainResult == CG_SUCCESS ? schedulerResult : drainResult;

    uint32_t pauseEvent = STREAM_PAUSED_EVENT;
    if (context.scheduler_length == 0) {
        context.evtQueue->pause();
        pauseEvent = EVENT_PAUSED_EVENT;
    }
    const uint32_t flags = osEventFlagsWait(cg_streamReplyEvent, pauseEvent, osFlagsWaitAny, timeoutTicks(1000));
    if (const int error = runtimeError.load(); error != CG_SUCCESS) return error;
    if ((flags & osFlagsError) || !(flags & pauseEvent)) return CG_OS_ERROR;
    parked = true;
    context.evtQueue->clear();
    return drainResult == CG_SUCCESS ? schedulerResult : drainResult;
}

int stream_reset_and_resume()
{
    if (!parked) return CG_RESUME_FAILURE;
    resetApplication();
    if (!stream_resume_scheduler(&context)) return CG_RESUME_FAILURE;
    if (const int error = runtimeError.load(); error != CG_SUCCESS) return error;
    parked = false;
    if (context.scheduler_length) osSemaphoreRelease(resumeReady);
    return CG_SUCCESS;
}

void stream_free_all()
{
    if (!application) return;
    if (threadsStarted) stream_stop_threads();
    EventQueue::setHandler(nullptr, nullptr);
    if (context.evtQueue) context.evtQueue->clear();
    if (schedulerInitialized) application->free();
    delete context.evtQueue;
    if (resumeReady) osSemaphoreDelete(resumeReady);
    if (runChanged) osSemaphoreDelete(runChanged);
    if (memoryInitialized) stream_free_memory();
    context = {};
    application = nullptr;
    resumeReady = nullptr;
    runChanged = nullptr;
    memoryInitialized = schedulerInitialized = threadsStarted = parked = false;
}

int stream_run_app(const StreamApplication& app, StreamRunService* service)
{
    if (application) return CG_INIT_FAILURE;
    int result = service ? service->prepareRun() : CG_SUCCESS;
    while (result == CG_SUCCESS) {
        result = threadsStarted ? stream_reset_and_resume() : stream_configure_and_start(app);
        if (result == CG_SUCCESS && service) {
            int request = CG_SUCCESS;
            while (!stream_app_finished()) {
                if (request == CG_SUCCESS) {
                    request = service->poll();
                    if (request != CG_SUCCESS) stream_request_pause();
                }
                osSemaphoreAcquire(runChanged, timeoutTicks(100));
            }
            result = stream_wait_for_app();
            if (result == CG_STOP_SCHEDULER && request != CG_SUCCESS) result = request;
        } else if (result == CG_SUCCESS) {
            result = stream_wait_for_app();
        }
        if (!parked || result != CG_STOP_SCHEDULER || !service) stream_free_all();
        if (!service) break;
        result = service->finishRun(result);
        if (result == CG_SUCCESS) result = service->prepareRun();
    }
    if (application) stream_free_all();
    return result == CG_STOP_SCHEDULER ? CG_SUCCESS : result;
}
