// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_params.h"
#include "scheduler_app.h"
#include "stream_init.hpp"

/** Run successive SDS patterns on one initialized scheduler and runtime. */
extern "C" int app_main(void) {
  HardwareParams hardware{};
  int result = hardware_params_init(&hardware);
  if (result == CG_SUCCESS) {
    app_params_set_hardware(&hardware);
    app_params_set_run_state(hardware.run);
    const StreamApplication app{
        [](void *queue) { return init_scheduler_app(queue, &appParams); },
        free_scheduler_app,
        scheduler_app,
        reset_fifos_scheduler_app,
        [](int32_t id) -> void * { return get_scheduler_app_node(id); },
        STREAM_APP_NB_IDENTIFIED_NODES,
        STREAM_APP_SCHED_LEN,
        hardware.run,
    };
    result = stream_run_app(app, hardware.service);
    app_params_set_hardware(nullptr);
    app_params_set_run_state(nullptr);
  }
  if (hardware.stats && result != CG_SUCCESS)
    hardware.stats->runResult = result;
  hardware_params_uninit(&hardware);
  return result;
}
