// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_params.h"
#include "gain_self_test.hpp"
#include "scheduler_app.h"
#include "stream_init.hpp"
#include "stream_types.h"

extern "C" {
StreamStats stream_stats;
volatile int32_t pipeline_error;
}

namespace {
int initialize_graph(void* queue)
{
    return init_scheduler_app(queue, &appParams);
}

void* find_graph_node(int32_t id)
{
    return get_scheduler_app_node(id);
}
}

extern "C" int app_main(void)
{
    HardwareParams hardware{};
    int error = hardware_params_init(&hardware);
    if (!error) error = gain_self_test(hardware);
    if (!error) {
        app_params_set_hardware(&hardware);
        const StreamApplication app{
            initialize_graph,
            free_scheduler_app,
            scheduler_app,
            reset_fifos_scheduler_app,
            find_graph_node,
            STREAM_APP_NB_IDENTIFIED_NODES,
            STREAM_APP_SCHED_LEN
        };
        error = stream_run_app(app);
        app_params_set_hardware(nullptr);
    }
    hardware_params_uninit(&hardware);
    pipeline_error = error;
    return error;
}
