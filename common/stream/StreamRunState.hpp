// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <atomic>

/**
 * @file StreamRunState.hpp
 * @brief Shared dataflow run control.
 */

/**
 * @brief Coordinate pause and graceful completion between the runner and dataflow.
 * @details With run_control enabled in the graph generator, bind the same
 * instance to appParams.run and StreamApplication::run. Give any shared audio
 * SDS session for the graph that instance too. Keep it alive until the runner
 * releases the graph. The application issues requests through the atomic flags
 * or the corresponding runner functions. The runner clears the flags and
 * completion state before each run.
 * @see stream_request_pause(), stream_request_finish()
 */
struct StreamRunState {
    /** Request a pause before the next node fires. The runner skips output drain. */
    std::atomic<bool> stopRequested{false};
    /** Request a graceful finish at the next iteration boundary. */
    std::atomic<bool> finishRequested{false};
    /** Indicates source EOF or a graceful finish. The dataflow thread sets it
     * so the runner can drain pending output before pausing the event worker.
     */
    bool endOfInput = false;
};
