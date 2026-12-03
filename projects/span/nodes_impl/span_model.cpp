// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "span_model.hpp"

#include "../benchmark_fixture.hpp"
#include "../demo_state.hpp"
#include "../model_expectations.hpp"
#include "../program_loader.hpp"
#include "embedded_runtime.hpp"
#include "RTE_Components.h"
#include CMSIS_device_header
#include "main.h"
#include "model_pte.h"

#ifdef SPAN_MODEL_BENCHMARK_ONLY
#error Select the fully accurate or lower_accuracy SPAN variant before building the demo.
#endif

#include <executorch/runtime/core/memory_allocator.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace span {
namespace {
using namespace executorch::aten;
using namespace executorch::runtime;
using arm::embedded::EmbeddedModule;
constexpr unsigned count = methodNames.size();
constexpr unsigned edge = inputTileEdge;
constexpr unsigned inputCount = 3 * edge * edge;
constexpr unsigned featureCount = 60 * edge * edge;
constexpr unsigned outputCount = inputCount * demoScale * demoScale;
constexpr auto &expectations = demoScale == 2 ? x2Expectations : x3Expectations;
alignas(32) uint8_t methodPool[512 * 1024];
alignas(32) uint8_t tempPool[modelTempBytes] __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t arena[modelArenaBytes] __attribute__((section(".bss.ai_pool")));
alignas(32) float startupInput[inputCount] __attribute__((section(".bss.ai_pool")));
alignas(32) float features[featureCount] __attribute__((section(".bss.ai_pool")));
alignas(32) float skip[featureCount] __attribute__((section(".bss.ai_pool")));
Span<uint8_t> arenaBuffer(arena, sizeof(arena));
HierarchicalAllocator planned(Span<Span<uint8_t>>(&arenaBuffer, 1));
}

int model_init(void **opaque) {
    const auto *model = demoScale == 2
        ? reinterpret_cast<const uint8_t *>(MODEL_ASSET_SR2_ADDRESS) : model_pte;
    const size_t bytes = demoScale == 2 ? MODEL_ASSET_SR2_SIZE_BYTES : model_pte_size;
    const uint32_t expected = demoScale == 2 ? MODEL_ASSET_SR2_CRC32 : MODEL_PTE_CRC32;
    if (demoScale == 3 && bytes != MODEL_PTE_SIZE_BYTES) return -1;
    uint32_t crc = 0xffffffffU;
    for (size_t i = 0; i < bytes; ++i) {
        crc ^= model[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    spanDemoStats.crc32 = ~crc;
    if (spanDemoStats.crc32 != expected) return -1;
    size_t programBytes = 0;
    auto loader = make_program_loader(model, bytes, programBytes);
    if (!loader) return -2;
    spanDemoStats.program_bytes = programBytes;
    auto *module = arm::embedded::initialize_runtime(model, bytes, methodPool, sizeof(methodPool),
                                                     tempPool, sizeof(tempPool), std::move(loader));
    if (!module) return -3;
    for (const auto *method : methodNames) {
        const auto status = module->load_method(method, &planned);
        if (status != Error::Ok) return static_cast<int>(status);
    }
    *opaque = module;
    return 0;
}

int run_tile(void *opaque, const float *input, const float **result) {
    auto *module = static_cast<EmbeddedModule *>(opaque);
    std::array<SizesType, 4> inputShape{1, 3, edge, edge};
    std::array<SizesType, 4> featureShape{1, 60, edge, edge};
    std::array<DimOrderType, 4> order{0, 1, 2, 3};
    TensorImpl inputImpl(ScalarType::Float, 4, inputShape.data(), const_cast<float *>(input), order.data());
    TensorImpl featureImpl(ScalarType::Float, 4, featureShape.data(), features, order.data());
    TensorImpl skipImpl(ScalarType::Float, 4, featureShape.data(), skip, order.data());
    const uint32_t start = osKernelGetTickCount();
    ethos_benchmark_reset();
    for (unsigned i = 0; i < count; ++i) {
        const bool tail = i + 1 == count;
        const EValue first(i ? Tensor(&featureImpl) : Tensor(&inputImpl));
        const auto output = tail
            ? module->execute(methodNames[i], std::vector<EValue>{first, EValue(Tensor(&skipImpl))})
            : module->execute(methodNames[i], first);
        if (!output.ok()) return static_cast<int>(output.error());
        if (output->size() != 1 || !output->front().isTensor()) return -4;
        const auto tensor = output->front().toTensor();
        if (tensor.scalar_type() != ScalarType::Float ||
            tensor.numel() != (tail ? outputCount : featureCount)) return -5;
        const auto *data = tensor.const_data_ptr<float>();
        if (tail) *result = data;
        else {
            std::memcpy(features, data, sizeof(features));
            if (!i) std::memcpy(skip, data, sizeof(skip));
        }
    }
    spanDemoStats.last_tile_ticks = osKernelGetTickCount() - start;
    spanDemoStats.delegate_calls += ethos_benchmark.invocations;
    spanDemoStats.npu_cycles += ethos_benchmark.cycles;
    spanDemoStats.overflow |= ethos_benchmark.overflow;
    if (ethos_benchmark.invocations != expectations.totalDelegateCalls() || ethos_benchmark.overflow) return -6;
    ++spanDemoStats.tiles_completed;
    return 0;
}

int startup_check(void *module, const float **result) {
    constexpr auto &fixture = demoScale == 2 ? benchmarkTileX2 : benchmarkTileX3;
    constexpr auto &golden = expectations.tailSamples;
    for (unsigned i = 0; i < inputCount; ++i) startupInput[i] = fixture[i] / 255.0F;
    const int status = run_tile(module, startupInput, result);
    if (status) return status;
    const float *data = *result;
    constexpr float tolerance = expectations.tailTolerance;
    if (!std::all_of(data, data + outputCount, [](float value) { return std::isfinite(value); }) ||
        !(std::abs(data[0] - golden[0]) <= tolerance) ||
        !(std::abs(data[outputCount / 2] - golden[1]) <= tolerance) ||
        !(std::abs(data[outputCount - 1] - golden[2]) <= tolerance)) return -7;
    spanDemoStats.startup_tile_ticks = spanDemoStats.last_tile_ticks;
    return 0;
}
}
