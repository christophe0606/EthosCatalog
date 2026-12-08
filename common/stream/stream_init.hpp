// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "stream_runtime_init.hpp"

/**
 * @file stream_init.hpp
 * @brief Initialize, supervise and release an application using CMSIS Stream.
 */

struct StreamRunState;

/**
 * @brief Bind a generated scheduler to the common runner.
 * @details Keep the descriptor and its run state alive through stream_free_all().
 * The runner supports one active application at a time.
 */
struct StreamApplication {
    /** Construct FIFOs and nodes using the application's initialized parameters.
     * Initialize any backing storage that must contain data before the first firing.
     */
    int (*init)(void* eventQueue);
    /** Release scheduler allocations, including after a partial init failure. */
    void (*free)();
    /** Execute the generated dataflow schedule and write its exit status. */
    stream_scheduler scheduler;
    /** Reset FIFO positions and storage when the RTOS resumes the graph. */
    stream_reset_fifos resetFifos;
    /** Look up an identified node. This can be null when identifiedNodes is zero. */
    get_scheduler_node getNode;
    /** Number of entries exposed by getNode. */
    uint32_t identifiedNodes;
    /** Number of firings in one iteration. Zero denotes an event-only graph. */
    uint32_t scheduleLength;
    /** Optional shared control state. Use the same state in the generated scheduler. */
    StreamRunState* run = nullptr;
};

/** @brief Optional hardware service called by stream_run_app() on the application thread. */
class StreamRunService {
public:
    virtual ~StreamRunService() = default;

    /**
     * @brief Prepare hardware endpoints for the next run while the workers are parked or absent.
     * @return CG_SUCCESS to start or resume the graph, CG_STOP_SCHEDULER to end
     * the application normally, or an error to return to the caller.
     */
    virtual int prepareRun() = 0;

    /**
     * @brief Service the hardware periodically while the graph runs.
     * @return CG_SUCCESS to keep running, CG_STOP_SCHEDULER to request a pause,
     * or an error to request a pause and report to finishRun().
     */
    virtual int poll() = 0;

    /**
     * @brief Finish a prepared run after the workers are parked or released.
     * @param result Scheduler completion, pause, or error status. A startup
     * failure after a successful prepareRun() is also reported here.
     * @return CG_SUCCESS to prepare another run, CG_STOP_SCHEDULER to end
     * the application normally, or an error to return to the caller.
     */
    virtual int finishRun(int result) = 0;
};

/**
 * @brief Allocate Stream runtime resources, initialize the graph and start its workers.
 * @param app Scheduler bindings and optional shared run state.
 * @return CG_SUCCESS when both workers start, or an error after releasing any partial setup.
 * @note Call on the application thread after initializing hardware. Use
 * stream_free_all() to release a successfully started graph.
 */
int stream_configure_and_start(const StreamApplication& app);

/**
 * @brief Request a pause of the active graph at the next node boundary.
 * @details The request returns immediately. The application thread calls
 * stream_wait_for_app() to wait for the workers to park. An event-only graph
 * parks its event worker when the application thread processes the request.
 * @pre Serialize requests with application startup and teardown.
 */
void stream_request_pause();

/**
 * @brief Request graceful completion at the next dataflow iteration boundary.
 * @details Output nodes that implement the drain interface complete their
 * pending output before the RTOS parks its event worker.
 * @return True when the request was recorded. False when no active dataflow
 * graph has shared run state. The scheduler must be generated with run control.
 * @pre Serialize requests with application startup and teardown.
 */
bool stream_request_finish();

/**
 * @brief Poll for scheduler completion or a runtime error without blocking.
 * @return True when the application thread can proceed to stream_wait_for_app().
 * @note Use stream_wait_for_app() before accessing parked nodes or closing endpoints.
 */
bool stream_app_finished();

/**
 * @brief Wait for a started run to complete, fail, or reach a requested pause.
 * @return CG_STOP_SCHEDULER when the graph is parked and can resume. Otherwise
 * returns the scheduler or runtime status, including output drain errors.
 * @details For a dataflow pause with the event queue paused, wait for the
 * event worker to report any pending error and acknowledge its pause.
 * @note Call on the application thread. Use stream_free_all() on failure
 * before releasing any hardware endpoints still referenced by workers.
 */
int stream_wait_for_app();

/**
 * @brief Reset node state and resume the existing workers and graph.
 * @details The RTOS resets the FIFOs and calls the node resume hooks. The
 * scheduler is released after both workers acknowledge resume.
 * @pre stream_wait_for_app() returned CG_STOP_SCHEDULER for this graph.
 * @return CG_SUCCESS on resume, or an error. Release the graph on failure.
 */
int stream_reset_and_resume();

/**
 * @brief Stop and join the workers, then free the graph and Stream runtime resources.
 * @note Call on the application thread before uninitializing hardware.
 */
void stream_free_all();

/**
 * @brief Run and release a Stream application using the optional hardware service.
 * @param app Scheduler bindings and optional shared run state.
 * @param service Optional service to prepare, poll and finish each run. A null
 * service starts the graph immediately and executes a single run.
 * @return CG_SUCCESS on normal completion, or an error. The caller can
 * uninitialize hardware after this function returns.
 * @note Call on the application thread after initializing hardware.
 */
int stream_run_app(const StreamApplication& app, StreamRunService* service = nullptr);
