// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "RTE_Components.h"
#include CMSIS_device_header

#include "benchmark_fixture.h"
#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "main.h"
#include "model_pte.h"
#include "nodes_impl/rps_model.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>

extern "C" uint32_t GetSystemAXIClock(void);

namespace {
constexpr unsigned samplesPerFrame = 5;
constexpr unsigned frameCount = std::size(rps_fixture::frames);
constexpr unsigned samplesPerMethod = samplesPerFrame * frameCount;
constexpr size_t inputBytes = sizeof(rps_fixture::frames[0].rgb);

struct Getter {
    const char* name;
    double expected;
    bool scale;
};

// Constants from the pinned PTE's scalar EValues, in program order.
constexpr Getter getters[]{
    {"input0_scale", 0.018649335950613022, true},
    {"input0_zp", -14, false},
    {"input0_quant_min", -128, false},
    {"input0_quant_max", 127, false},
    {"input0_dtype", 1, false},
    {"output0_scale", 4.433094024658203, true},
    {"output0_zp", -128, false},
    {"output0_quant_min", -128, false},
    {"output0_quant_max", 127, false},
    {"output0_dtype", 1, false},
};
constexpr unsigned methodCount = 1 + std::size(getters);

alignas(32) int8_t input[inputBytes] __attribute__((section(".bss.ai_pool")));

struct Timing {
    uint64_t cycles;
    uint64_t active_cycles;
    uint32_t wall_ticks;
    uint32_t invocations;
    uint32_t overflow;
};
struct MethodResult {
    Timing samples[samplesPerMethod];
    uint32_t completed;
    int32_t status;
    uint32_t method_pool_before;
    uint32_t method_pool_peak;
    uint32_t temp_pool_before;
    uint32_t temp_pool_peak;
    double metadata;
};
}

extern "C" {
volatile int32_t rps_benchmark_status = -1;
volatile uint32_t rps_benchmark_timer_hz;
volatile uint32_t rps_benchmark_cpu_hz;
volatile uint32_t rps_benchmark_npu_hz;
volatile uint32_t rps_benchmark_model_bytes;
volatile uint32_t rps_benchmark_input_bytes;
volatile uint32_t rps_benchmark_weights_bytes;
volatile uint32_t rps_benchmark_arena_bytes;
volatile int8_t rps_benchmark_logits[frameCount][4];
volatile MethodResult rps_benchmark_methods[methodCount];

/** @brief Stable debugger breakpoint after the measurements have been recorded. */
__attribute__((noinline)) void rps_benchmark_done()
{
    __DMB();
}
}

namespace {
/** @brief Snapshot the common PMU counters for one completed call. */
bool record(volatile MethodResult& result, uint32_t ticks, uint32_t expectedInvocations)
{
    auto& sample = result.samples[result.completed];
    sample.wall_ticks = ticks;
    sample.cycles = ethos_benchmark.cycles;
    sample.active_cycles = ethos_benchmark.active_cycles;
    sample.invocations = ethos_benchmark.invocations;
    sample.overflow = ethos_benchmark.overflow;
    ++result.completed;
    return ticks && sample.invocations == expectedInvocations && !sample.overflow &&
           sample.cycles == sample.active_cycles && (sample.cycles != 0) == (expectedInvocations != 0);
}

/** @brief Measure independently loaded forward calls on the paired RGB fixtures. */
int benchmark_forward(RpsModel& model, volatile MethodResult& result)
{
    bool parity = true;
    bool counters = true;
    for (unsigned index = 0; index < frameCount; ++index) {
        const auto& frame = rps_fixture::frames[index];
        int8_t warmup[4];
        rps_prepare_input(frame.rgb, input);
        const int warmupStatus = rps_forward(model, input, warmup);
        if (warmupStatus) return warmupStatus;
        const int maxLogit = *std::max_element(std::begin(warmup), std::end(warmup));
        for (unsigned output = 0; output < std::size(warmup); ++output) {
            rps_benchmark_logits[index][output] = warmup[output];
            // A softmax recording recovers logit differences in quantized units.
            if (warmup[output] - maxLogit != frame.centered[output]) parity = false;
        }
        for (unsigned run = 0; run < samplesPerFrame; ++run) {
            int8_t logits[4];
            uint32_t ticks;
            ethos_benchmark_reset();
            const int status = rps_forward(model, input, logits, &ticks);
            if (status) return status;
            if (!record(result, ticks, 1)) counters = false;
            if (std::memcmp(logits, warmup, sizeof(logits))) parity = false;
        }
    }
    rps_benchmark_weights_bytes = ethos_benchmark.weights_size;
    rps_benchmark_arena_bytes = ethos_benchmark.arena_size;
    if (!counters) return -501;
    return parity ? 0 : -502;
}

/** @brief Measure a warm zero-input accessor and validate its scalar type and value. */
int benchmark_getter(arm::embedded::EmbeddedModule& module, const Getter& getter,
                     volatile MethodResult& result)
{
    const std::string name{getter.name};
    const auto warmup = module.get(name);
    if (!warmup.ok()) return -static_cast<int>(warmup.error());
    bool valuesMatch = true;
    bool counters = true;
    for (unsigned run = 0; run < samplesPerMethod; ++run) {
        ethos_benchmark_reset();
        const uint32_t start = osKernelGetSysTimerCount();
        const auto value = module.get(name);
        const uint32_t ticks = osKernelGetSysTimerCount() - start;
        if (!value.ok()) return -static_cast<int>(value.error());
        if (!record(result, ticks, 0)) counters = false;
        if ((getter.scale && !value->isDouble()) || (!getter.scale && !value->isInt())) {
            valuesMatch = false;
            continue;
        }
        const double scalar = getter.scale ? value->toDouble() : static_cast<double>(value->toInt());
        result.metadata = scalar;
        if (std::memcmp(&scalar, &getter.expected, sizeof(scalar))) valuesMatch = false;
    }
    if (!counters) return -503;
    return valuesMatch ? 0 : -504;
}
}

/** @brief Run the benchmark without SDS, USB, or live camera input. */
extern "C" int app_main()
{
    rps_benchmark_timer_hz = osKernelGetSysTimerFreq();
    rps_benchmark_cpu_hz = SystemCoreClock;
    rps_benchmark_npu_hz = GetSystemAXIClock();
    rps_benchmark_model_bytes = model_pte_size;
    rps_benchmark_input_bytes = sizeof(input);
    RpsModel* model = nullptr;
    int status = rps_load(model);
    if (!status) {
        auto& module = rps_module(*model);
        const auto count = module.num_methods();
        if (!count.ok() || count.get() != methodCount) {
            status = -505;
        } else {
            for (unsigned index = 0; index < methodCount; ++index) {
                auto& result = rps_benchmark_methods[index];
                const auto before = arm::embedded::runtime_memory_usage();
                result.method_pool_before = before.method_peak;
                result.temp_pool_before = before.temp_peak;
                result.status = index ? benchmark_getter(module, getters[index - 1], result)
                                      : benchmark_forward(*model, result);
                const auto after = arm::embedded::runtime_memory_usage();
                result.method_pool_peak = after.method_peak;
                result.temp_pool_peak = after.temp_peak;
                if (!status) status = result.status;
            }
        }
    }
    rps_benchmark_status = status;
    rps_benchmark_done();
    return status;
}
