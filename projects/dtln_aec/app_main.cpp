// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "dtln_runtime.h"
#include "benchmark.h"
#include "app_params.h"
#include "scheduler_app.h"
#include "stream_init.hpp"

extern "C" {
volatile int32_t pipeline_error;

int app_main(void)
{
    int error = dtln_runtime_init();
    if (!error) error = dtln_startup_benchmark();
    if (!error) {
        HardwareParams hardware{};
        error = hardware_params_init(&hardware);
        if (!error) {
            app_params_set_hardware(&hardware);
            app_params_set_run_state(hardware.run);
            const StreamApplication app{
                [](void* queue) { return init_scheduler_app(queue, &appParams); },
                free_scheduler_app,
                scheduler_app,
                reset_fifos_scheduler_app,
                [](int32_t id) -> void* { return get_scheduler_app_node(id); },
                STREAM_APP_NB_IDENTIFIED_NODES,
                STREAM_APP_SCHED_LEN,
                hardware.run
            };
            error = stream_run_app(app, hardware.streamService);
            app_params_set_hardware(nullptr);
        }
        hardware_params_uninit(&hardware);
    }
    pipeline_error = error;
    return error;
}
}
