// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

#if !defined(DETECTION_NETWORK_ONLY)
#include "app_params.h"
#include "scheduler_app.h"
#include "stream_init.hpp"
#include "CameraCaptureSession.hpp"

#include <cstdio>

extern "C" {
extern StreamStats stream_stats;
extern volatile uint32_t detection_demo_started, detection_heartbeat;
}

namespace {
/** @brief Publish live startup and heartbeat diagnostics from the application thread. */
class DetectionRunService final : public StreamRunService {
public:
    int prepareRun() override { return CG_SUCCESS; }

    int poll() override
    {
        const uint32_t tick = osKernelGetTickCount();
        if (!detection_demo_started) {
            detection_demo_started = 1;
            std::printf("Detection live CMSIS Stream: started, %d ms frame budget\n",
                        DETECTION_FRAME_PERIOD_MS);
            std::fflush(stdout);
        } else if (tick - heartbeat_tick_ < ticks_per_second_) {
            return CG_SUCCESS;
        }
        heartbeat_tick_ = tick;
        ++detection_heartbeat;
        return CG_SUCCESS;
    }

    int finishRun(int result) override
    {
        // This live graph has a single run. Forward failures to app_main.
        return result == CG_SUCCESS ? CG_STOP_SCHEDULER : result;
    }

private:
    const uint32_t ticks_per_second_ = osKernelGetTickFreq();
    uint32_t heartbeat_tick_ = 0;
};
}

/** @brief Run the generated graph with initialized hardware until it stops. */
int run_detection_stream(HardwareParams& hardware)
{
    app_params_set_hardware(&hardware);
    const StreamApplication app{
        [](void* queue) { return init_scheduler_app(queue, &appParams); },
        free_scheduler_app, scheduler_app, reset_fifos_scheduler_app,
        [](int32_t id) -> void* { return get_scheduler_app_node(id); },
        STREAM_APP_NB_IDENTIFIED_NODES, STREAM_APP_SCHED_LEN,
    };
    DetectionRunService service;
    const int error = stream_run_app(app, &service);
    app_params_set_hardware(nullptr);

    // The runner joins the workers before the application reads their state
    // or releases hardware backing the graph's event buffers.
    record_camera_capture_stats();
    if (error == CameraCaptureSession::ownership_error) ++stream_stats.ownership_errors;
    return error;
}
#endif
