// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_params.h"
#include "scheduler_app.h"
#include "stream_init.hpp"

#if defined(RETINAFACE_SDS) && !RETINAFACE_GRAPH_USES_SDS
#error "For RetinaFace_Demo, regenerate the SDS graph with app.py --mode sds."
#elif !defined(RETINAFACE_SDS) && RETINAFACE_GRAPH_USES_SDS
#error "For RetinaFace_Camera, regenerate the camera graph with app.py --mode camera."
#endif

extern "C" {
extern volatile RetinaFaceStats retinaface_stats;

int app_main(void)
{
    HardwareParams hardware{};
    int result = hardware_params_init(&hardware);
    if (!result) {
        app_params_set_hardware(&hardware);
        appParams.run = hardware.run;
        const StreamApplication app{
            [](void* queue) { return init_scheduler_app(queue, &appParams); },
            free_scheduler_app, scheduler_app, reset_fifos_scheduler_app,
            [](int32_t id) -> void* { return get_scheduler_app_node(id); },
            STREAM_APP_NB_IDENTIFIED_NODES, STREAM_APP_SCHED_LEN, hardware.run,
        };
        result = stream_run_app(app, hardware.service);
    }
    if (result) retinaface_stats.pipeline_status = result;
    hardware_params_uninit(&hardware);
    return result;
}
}
