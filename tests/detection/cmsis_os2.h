// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

using osEventFlagsId_t = void*;
using osThreadId_t = void*;
struct osThreadAttr_t {
    const char* name;
    uint32_t attr_bits, priority, stack_size;
};
inline constexpr uint32_t osFlagsWaitAny = 0;
inline constexpr uint32_t osFlagsError = 0x80000000U;
inline constexpr uint32_t osWaitForever = UINT32_MAX;
inline constexpr uint32_t osThreadJoinable = 1;
inline constexpr uint32_t osPriorityAboveNormal = 32;

// The host graph runs blocking capture. No RTOS worker resources are available.
inline osEventFlagsId_t osEventFlagsNew(const void*) { return nullptr; }
inline uint32_t osEventFlagsSet(osEventFlagsId_t, uint32_t) { return osFlagsError; }
inline uint32_t osEventFlagsWait(osEventFlagsId_t, uint32_t, uint32_t, uint32_t) { return osFlagsError; }
inline void osEventFlagsDelete(osEventFlagsId_t) {}
inline osThreadId_t osThreadNew(void (*)(void*), void*, const osThreadAttr_t*) { return nullptr; }
inline void osThreadJoin(osThreadId_t) {}

using osMemoryPoolId_t = void*;
struct osMemoryPoolAttr_t {
    const char* name;
    void* mp_mem;
    uint32_t mp_size;
};
osMemoryPoolId_t osMemoryPoolNew(uint32_t count, uint32_t bytes, const osMemoryPoolAttr_t* attributes);
uint32_t osMemoryPoolGetBlockSize(osMemoryPoolId_t pool);
void* osMemoryPoolAlloc(osMemoryPoolId_t pool, uint32_t timeout);
int osMemoryPoolFree(osMemoryPoolId_t pool, void* block);

extern uint32_t test_tick;
inline uint32_t osKernelGetTickCount() { return test_tick; }
inline uint32_t osKernelGetTickFreq() { return 1000; }
inline uint32_t osKernelGetSysTimerCount() { return test_tick * 1000; }
inline uint32_t osKernelGetSysTimerFreq() { return 1000000; }
inline void osDelay(uint32_t ticks) { test_tick += ticks; }
