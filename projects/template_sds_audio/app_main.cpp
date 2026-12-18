// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "StreamRunState.hpp"
#include "app_config.hpp"
#include "scheduler_app.h"
#include "stream_init.hpp"

/** @brief Run the playback graph and release resources after both workers stop.
 */
extern "C" int app_main() {
  StreamRunState run;
  HardwareParams hardware{};
  int status = hardware_params_init(hardware, run);
  if (status == CG_SUCCESS) {
    app_params_set_hardware(&hardware);
    app_params_set_run_state(&run);
    const StreamApplication app{
        [](void *queue) { return init_scheduler_app(queue, &appParams); },
        free_scheduler_app,
        scheduler_app,
        reset_fifos_scheduler_app,
        [](int32_t id) -> void * { return get_scheduler_app_node(id); },
        STREAM_APP_NB_IDENTIFIED_NODES,
        STREAM_APP_SCHED_LEN,
        &run,
    };
    status = stream_run_app(app, hardware.service);
    app_params_set_run_state(nullptr);
    app_params_set_hardware(nullptr);
  }
  hardware_params_uninit();
  return status;
}
