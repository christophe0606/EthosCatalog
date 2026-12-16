// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "RTE_Components.h"
#include CMSIS_device_header
#include "benchmark_fixture.hpp"
#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "main.h"
#include "model_expectations.hpp"
#include "model_pte.h"
#include "program_loader.hpp"

#include <executorch/runtime/core/memory_allocator.h>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>

#ifndef SPAN_BENCHMARK_SCALE
#define SPAN_BENCHMARK_SCALE 3
#endif

namespace {
using namespace executorch::aten;
using namespace executorch::runtime;

constexpr unsigned scale = SPAN_BENCHMARK_SCALE;
constexpr unsigned edge = 21;
constexpr unsigned inputCount = 3 * edge * edge;
constexpr unsigned featureCount = 60 * edge * edge;
constexpr unsigned outputCount = inputCount * scale * scale;
constexpr unsigned runs = 5;
using span::methodNames;
constexpr unsigned methodCount = methodNames.size();
constexpr auto &expectations = scale == 2 ? span::x2Expectations : span::x3Expectations;

#ifdef SPAN_MODEL_INTEGER_IO
using ModelValue = int8_t;
constexpr auto modelScalarType = ScalarType::Char;
#else
using ModelValue = float;
constexpr auto modelScalarType = ScalarType::Float;
#endif

// Method metadata is CPU-only. Keep the delegate scratch and tensors in SRAM0.
alignas(32) uint8_t methodPool[512 * 1024];
alignas(32) uint8_t tempPool[span::modelTempBytes] __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t arena[span::modelArenaBytes] __attribute__((section(".bss.ai_pool")));
alignas(32) ModelValue input[inputCount] __attribute__((section(".bss.ai_pool")));
alignas(32) ModelValue feature[featureCount] __attribute__((section(".bss.ai_pool")));
alignas(32) ModelValue skip[featureCount] __attribute__((section(".bss.ai_pool")));

Span<uint8_t> arenaBuffer(arena, sizeof(arena));
HierarchicalAllocator planned(Span<Span<uint8_t>>(&arenaBuffer, 1));

struct Sample {
    uint32_t ticks;
    uint32_t kernelTicks;
    uint32_t delegateCalls;
    uint64_t npuCycles;
    uint64_t activeCycles;
    uint32_t overflow;
};

volatile uint32_t weightsPeak;
volatile uint32_t arenaPeak;

bool valid_sample_values(const ModelValue *values, size_t elements) {
#ifndef SPAN_MODEL_INTEGER_IO
    // Inspect the IEEE-754 exponent so this check also works with -ffast-math.
    for (size_t i = 0; i < elements; ++i) {
        uint32_t bits;
        static_assert(sizeof(bits) == sizeof(values[i]));
        std::memcpy(&bits, values + i, sizeof(bits));
        if ((bits & 0x7f800000U) == 0x7f800000U) return false;
    }
#else
    // Every signed INT8 code is valid. Output shape and type are checked separately.
    (void)values;
    (void)elements;
#endif
    return true;
}

ModelValue encode_rgb(uint8_t value) {
#ifdef SPAN_MODEL_INTEGER_IO
    // The INT8 entry point uses scale 1/255 and zero point -128.
    return static_cast<int8_t>(static_cast<int>(value) - 128);
#else
    return value / 255.0f;
#endif
}

void save_sample(volatile Sample &sample, uint32_t elapsed, uint32_t kernelElapsed) {
    sample.ticks = elapsed;
    sample.kernelTicks = kernelElapsed;
    sample.delegateCalls = ethos_benchmark.invocations;
    sample.npuCycles = ethos_benchmark.cycles;
    sample.activeCycles = ethos_benchmark.active_cycles;
    sample.overflow = ethos_benchmark.overflow;
}

void print_sample(unsigned method, unsigned index, const volatile Sample &sample) {
    std::printf("SPAN_SAMPLE %u %u %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu64 " %" PRIu64 " %" PRIu32 "\n",
                method, index, sample.ticks, sample.kernelTicks, sample.delegateCalls,
                sample.npuCycles, sample.activeCycles, sample.overflow);
}

uint32_t sample_bits(ModelValue value) {
    uint32_t bits = 0;
    static_assert(sizeof(value) <= sizeof(bits));
    std::memcpy(&bits, &value, sizeof(value));
    return bits;
}
}  // namespace

extern "C" {
volatile uint32_t span_crc32;
volatile uint32_t span_timer_hz;
volatile uint32_t span_kernel_hz;
volatile size_t span_program_bytes;
volatile uint32_t span_current_method;
volatile uint32_t span_completed_methods;
volatile uint32_t span_method_peak;
volatile uint32_t span_temp_peak;
volatile uint32_t span_runtime_error;
volatile unsigned span_output_elements[methodCount];
volatile ModelValue span_output_samples[methodCount][3];
volatile uint32_t span_weights_peak[methodCount];
volatile uint32_t span_arena_peak[methodCount];
volatile Sample span_samples[methodCount][runs];
volatile Sample span_tile_sample;

void ethosu_delegate_profile(unsigned, uint32_t, uint32_t weightsSize, uint64_t) {
    if (weightsSize > weightsPeak) weightsPeak = weightsSize;
    const uint32_t arenaSize = ethos_benchmark.arena_size;
    if (arenaSize > arenaPeak) arenaPeak = arenaSize;
}

__attribute__((noinline)) void span_benchmark_done() {
    __DMB();
}
}

namespace {
int benchmark() {
#if SPAN_BENCHMARK_SCALE == 2
    const auto *model = reinterpret_cast<const uint8_t *>(MODEL_ASSET_SR2_ADDRESS);
    const size_t modelBytes = MODEL_ASSET_SR2_SIZE_BYTES;
    const uint32_t expectedCrc = MODEL_ASSET_SR2_CRC32;
    constexpr auto &fixture = span::benchmarkTileX2;
#elif SPAN_BENCHMARK_SCALE == 3
    const auto *model = model_pte;
    const size_t modelBytes = model_pte_size;
    const uint32_t expectedCrc = MODEL_PTE_CRC32;
    constexpr auto &fixture = span::benchmarkTileX3;
    if (modelBytes != MODEL_PTE_SIZE_BYTES) return -1;
#else
#error Unsupported SPAN benchmark scale
#endif
    static_assert(sizeof(fixture) == inputCount);
    uint32_t crc = 0xffffffffU;
    for (size_t i = 0; i < modelBytes; ++i) {
        crc ^= model[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    span_crc32 = ~crc;
    if (span_crc32 != expectedCrc) return -1;

    size_t programBytes = 0;
    auto loader = span::make_program_loader(model, modelBytes, programBytes);
    if (!loader) return -10;
    span_program_bytes = programBytes;
    auto *module = arm::embedded::initialize_runtime(model, modelBytes,
        methodPool, sizeof(methodPool), tempPool, sizeof(tempPool), std::move(loader));
    if (!module) return -2;
    auto loaded = module->method_names();
    if (!loaded.ok()) return -3;
    if (loaded->size() != methodCount) return -4;
    for (unsigned i = 0; i < inputCount; ++i) input[i] = encode_rgb(fixture[i]);
    span_timer_hz = osKernelGetSysTimerFreq();
    span_kernel_hz = osKernelGetTickFreq();
    std::array<SizesType, 4> inputShape{1, 3, edge, edge};
    std::array<SizesType, 4> featureShape{1, 60, edge, edge};
    std::array<DimOrderType, 4> order{0, 1, 2, 3};
    TensorImpl inputImpl(modelScalarType, 4, inputShape.data(), input, order.data());
    TensorImpl featureImpl(modelScalarType, 4, featureShape.data(), feature, order.data());
    TensorImpl skipImpl(modelScalarType, 4, featureShape.data(), skip, order.data());

    const auto arguments_for = [&](unsigned index) {
        const EValue first(index == 0 ? Tensor(&inputImpl) : Tensor(&featureImpl));
        return index == methodCount - 1
            ? std::vector<EValue>{first, EValue(Tensor(&skipImpl))}
            : std::vector<EValue>{first};
    };

    for (unsigned index = 0; index < methodCount; ++index) {
        span_current_method = index;
        const char *name = methodNames[index];
        auto error = module->load_method(name, &planned);
        if (error != Error::Ok) {
            span_runtime_error = static_cast<uint32_t>(error);
            return -5;
        }
        const bool rgbOutput = index == methodCount - 1;
        const auto arguments = arguments_for(index);
        const uint32_t expectedInvocations = expectations.delegateCalls[index];
        weightsPeak = 0;
        arenaPeak = 0;
        for (unsigned attempt = 0; attempt <= runs; ++attempt) {
            ethos_benchmark_reset();
            const uint32_t kernelStart = osKernelGetTickCount();
            const uint32_t start = osKernelGetSysTimerCount();
            auto result = module->execute(name, arguments);
            const uint32_t elapsed = osKernelGetSysTimerCount() - start;
            const uint32_t kernelElapsed = osKernelGetTickCount() - kernelStart;
            if (!result.ok()) {
                span_runtime_error = static_cast<uint32_t>(result.error());
                return -6;
            }
            if (result->size() != 1 || !result->front().isTensor()) return -7;
            const auto output = result->front().toTensor();
            const size_t elements = output.numel();
            const bool validCount = elements == (rgbOutput ? outputCount : featureCount);
            if (output.scalar_type() != modelScalarType || !validCount) return -8;
            if (ethos_benchmark.invocations != expectedInvocations ||
                ethos_benchmark.cycles != ethos_benchmark.active_cycles ||
                ethos_benchmark.overflow) return -11;
            const auto *values = output.const_data_ptr<ModelValue>();
            if (attempt) {
                save_sample(span_samples[index][attempt - 1], elapsed, kernelElapsed);
            }
            if (attempt == runs) {
                if (!valid_sample_values(values, elements)) return -9;
                span_output_elements[index] = static_cast<unsigned>(elements);
                span_output_samples[index][0] = values[0];
                span_output_samples[index][1] = values[elements / 2];
                span_output_samples[index][2] = values[elements - 1];
                if (!rgbOutput) std::memcpy(feature, values, sizeof(feature));
                if (!index) std::memcpy(skip, values, sizeof(skip));
            }
        }
        span_weights_peak[index] = weightsPeak;
        span_arena_peak[index] = arenaPeak;
        ++span_completed_methods;
    }

    // Each stage is already warmed up. Measure the full tile once with the
    // intermediate copies and argument preparation included.
    ethos_benchmark_reset();
    const uint32_t tileStart = osKernelGetTickCount();
    const ModelValue *tileOutput = nullptr;
    for (unsigned index = 0; index < methodCount; ++index) {
        const auto result = module->execute(methodNames[index], arguments_for(index));
        if (!result.ok()) {
            span_runtime_error = static_cast<uint32_t>(result.error());
            return -12;
        }
        if (result->size() != 1 || !result->front().isTensor()) return -7;
        const auto output = result->front().toTensor();
        const bool rgbOutput = index == methodCount - 1;
        if (output.scalar_type() != modelScalarType ||
            output.numel() != (rgbOutput ? outputCount : featureCount)) return -8;
        const auto *values = output.const_data_ptr<ModelValue>();
        if (rgbOutput) tileOutput = values;
        else std::memcpy(feature, values, sizeof(feature));
        if (!index) std::memcpy(skip, values, sizeof(skip));
    }
    save_sample(span_tile_sample, 0, osKernelGetTickCount() - tileStart);
    if (ethos_benchmark.invocations != expectations.totalDelegateCalls() || ethos_benchmark.overflow ||
        ethos_benchmark.cycles != ethos_benchmark.active_cycles) return -13;
    const auto &reference = span_output_samples[methodCount - 1];
    if (!tileOutput || !valid_sample_values(tileOutput, outputCount) ||
        tileOutput[0] != reference[0] || tileOutput[outputCount / 2] != reference[1] ||
        tileOutput[outputCount - 1] != reference[2]) return -14;
    return 0;
}

/** Publish benchmark evidence over stdout after all timing intervals end. */
void report_benchmark(int status) {
    std::printf("SPAN_META %u %u %d %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32
                " %zu %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 "\n",
                scale, static_cast<unsigned>(sizeof(ModelValue)), status, span_runtime_error,
                span_crc32, span_timer_hz, span_kernel_hz, span_program_bytes,
                span_current_method, span_completed_methods, span_method_peak, span_temp_peak);
    if (status == 0) {
        for (unsigned method = 0; method < methodCount; ++method) {
            std::printf("SPAN_METHOD %u %u %" PRIu32 " %" PRIu32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 "\n",
                        method, span_output_elements[method], span_weights_peak[method], span_arena_peak[method],
                        sample_bits(span_output_samples[method][0]), sample_bits(span_output_samples[method][1]),
                        sample_bits(span_output_samples[method][2]));
            for (unsigned index = 0; index < runs; ++index) {
                print_sample(method, index, span_samples[method][index]);
            }
        }
        print_sample(methodCount, 0, span_tile_sample);
    }
    std::puts("SPAN_END");
    std::fflush(stdout);
}
}  // namespace

extern "C" int app_main() {
    std::printf("SPAN_BEGIN %u\n", scale);
    std::fflush(stdout);
    const int status = benchmark();
    const auto usage = arm::embedded::runtime_memory_usage();
    span_method_peak = usage.method_peak;
    span_temp_peak = usage.temp_peak;
    app_result = status;
    report_benchmark(status);
    span_benchmark_done();
    return status;
}
