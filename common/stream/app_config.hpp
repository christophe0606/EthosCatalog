// SPDX-License-Identifier: Apache-2.0
#pragma once
extern "C" {
#include "RTE_Components.h"
#include CMSIS_device_header
#include "cmsis_os2.h"
#include "datatypes.h"
#include "app_params.h"
}
#include "cg_enums.h"
#include "stream_rtos_events.h"
#ifdef STREAM_APP_RUN_CONTROL
#include "StreamRunState.hpp"
#define CG_BEFORE_ITERATION \
    if (appParams.run && appParams.run->finishRequested.load()) { \
        appParams.run->endOfInput = true; \
        cgStaticError = CG_STOP_SCHEDULER; goto errorHandling; \
    } \
    auto* const cgTiming = appParams.run && appParams.run->timing.budgetTicks ? &appParams.run->timing : nullptr; \
    const uint32_t cgIterationStart = cgTiming ? osKernelGetSysTimerCount() : 0; \
    if (cgTiming) cgTiming->excludedTicks = 0
#define CG_AFTER_ITERATION do { \
    if (cgTiming) cgTiming->record(osKernelGetSysTimerCount() - cgIterationStart); \
} while (0)
#define CG_STREAM_CHECK_STOP() do { \
    if (appParams.run && appParams.run->stopRequested.load()) { \
        cgStaticError = CG_STOP_SCHEDULER; goto errorHandling; \
    } \
} while (0)
#else
#define CG_STREAM_CHECK_STOP()
#endif
extern osEventFlagsId_t cg_streamEvent;
#ifndef CG_BEFORE_BUFFER
#define CG_BEFORE_BUFFER __ALIGNED(16) __attribute__((section(".bss.stream_fifo")))
#endif

#ifndef CG_APPLICATION_BEFORE_NODE_EXECUTION
#define CG_APPLICATION_BEFORE_NODE_EXECUTION(id)
#endif

#define CG_BEFORE_NODE_EXECUTION(id) do { \
    uint32_t flags = osEventFlagsWait(cg_streamEvent, STREAM_PAUSE_EVENT | STREAM_DONE_EVENT, osFlagsWaitAny, 0); \
    if (!(flags & osFlagsError)) { \
        if (flags & STREAM_DONE_EVENT) { cgStaticError = CG_STOP_SCHEDULER; goto errorHandling; } \
        if (flags & STREAM_PAUSE_EVENT) { cgStaticError = CG_PAUSED_SCHEDULER; goto errorHandling; } \
    } \
    CG_STREAM_CHECK_STOP(); \
    CG_APPLICATION_BEFORE_NODE_EXECUTION(id); \
} while (0);
