// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_params.h"
#include "scheduler_app.h"
#include "StreamRunState.hpp"
#include "stream_init.hpp"

extern "C" {
volatile int32_t pipeline_error;
}

namespace {
int initializeGraph(void *events) {
    return init_scheduler_app(events, &appParams);
}

void *findNode(int32_t id) { return get_scheduler_app_node(id); }
}

extern "C" int app_main(void) {
    StreamRunState run;
    HardwareParams hardware{};
    hardware.run = &run;
    int status = hardware_params_init(&hardware);
    if (!status) {
        app_params_set_hardware(&hardware);
        app_params_set_run_state(&run);
        const StreamApplication app{
            initializeGraph, free_scheduler_app, scheduler_app, reset_fifos_scheduler_app,
            findNode, STREAM_APP_NB_IDENTIFIED_NODES, STREAM_APP_SCHED_LEN, &run
        };
        status = stream_run_app(app, hardware.streamService);
        app_params_set_hardware(nullptr);
    }
    hardware_params_uninit(&hardware);
    pipeline_error = status;
    return status;
}
