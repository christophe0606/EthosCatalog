// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <atomic>

/**
 * @file StreamRunState.hpp
 * @brief Shared dataflow run control.
 */

/**
 * @brief Coordinate pause and graceful completion between the runner and
 * dataflow.
 * @details Call @c app_params_set_run_state() before scheduler initialization
 * with the same instance used by @c StreamApplication::run and any shared SDS
 * session. The setter binds each node's requested @c run_ pointer and also
 * binds @c appParams.run_ when @c run_control is enabled. Keep the state alive
 * until the runner releases the graph. The application issues requests
 * through the atomic flags or the corresponding runner functions. The runner
 * clears the flags and completion state before each run.
 * @see stream_request_pause(), stream_request_finish()
 */
struct StreamRunState {
  /** Request a pause before the next node fires. The runner skips output drain.
   */
  std::atomic<bool> stopRequested{false};
  /** Request a graceful finish at the next iteration boundary. */
  std::atomic<bool> finishRequested{false};
  /** Indicates source EOF or a graceful finish. The dataflow thread sets it
   * so the runner can drain pending output before pausing the event worker.
   */
  bool endOfInput = false;
};
