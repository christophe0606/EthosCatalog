// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "network.hpp"

#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "model_pte.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <vector>

extern "C" int e8_flash_set_read_clock(uint32_t hz);

extern "C" {
volatile uint32_t zipformer_model_crc;
volatile uint32_t zipformer_model_verified;
volatile uint32_t zipformer_planned_bytes[3];
volatile uint32_t zipformer_input_bytes;
volatile uint32_t zipformer_et_error;
}

namespace zipformer {
namespace {

using namespace executorch::aten;
using namespace executorch::runtime;

constexpr unsigned cacheCount = 35;
constexpr unsigned integerCacheCount = 5;
constexpr unsigned readClockHz = 100000000U;
alignas(32) uint8_t plannedStorage[APP_PLAN_POOL_SIZE] __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t tempStorage[APP_TEMP_POOL_SIZE] __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t methodStorage[APP_METHOD_POOL_SIZE] __attribute__((section(".bss.zipformer_cpu")));
alignas(32) uint8_t inputStorage[APP_INPUT_POOL_SIZE] __attribute__((section(".bss.zipformer_cpu")));

Span<uint8_t> buffer(plannedStorage, sizeof(plannedStorage));
HierarchicalAllocator allocator(Span<Span<uint8_t>>(&buffer, 1));
arm::embedded::EmbeddedModule *module;
size_t inputUsed;

int runtimeFailure(Error error) {
    zipformer_et_error = static_cast<uint32_t>(error);
    return -10;
}

// Read the uncached, aligned OSPI image as words. The generated CRC describes
// bytes in little-endian order and includes any partial final word.
uint32_t modelCrc(const unsigned char *data, size_t bytes) {
    constexpr uint32_t table[16] = {
        0, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
        0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8,
        0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    uint32_t crc = ~0U;
    const auto update = [&](uint8_t value) {
        crc ^= value;
        crc = (crc >> 4) ^ table[crc & 15U];
        crc = (crc >> 4) ^ table[crc & 15U];
    };
    while (bytes >= sizeof(uint32_t)) {
        const auto word = *reinterpret_cast<const volatile uint32_t *>(data);
        for (unsigned shift = 0; shift < 32; shift += 8) update(static_cast<uint8_t>(word >> shift));
        data += sizeof(word);
        bytes -= sizeof(word);
    }
    while (bytes != 0) {
        update(*data++);
        --bytes;
    }
    return ~crc;
}

struct Input {
    std::array<TensorImpl::SizesType, 8> sizes{};
    std::array<TensorImpl::DimOrderType, 8> order{};
    std::unique_ptr<TensorImpl> impl;
    size_t bytes = 0;
    void *data = nullptr;

    bool initialize(const TensorInfo &info) {
        const auto rank = info.sizes().size();
        if (rank > sizes.size()) return false;
        bytes = info.nbytes();
        inputUsed = (inputUsed + 31U) & ~size_t{31};
        if (inputUsed > sizeof(inputStorage) || bytes > sizeof(inputStorage) - inputUsed) return false;
        data = inputStorage + inputUsed;
        inputUsed += bytes;
        std::copy(info.sizes().begin(), info.sizes().end(), sizes.begin());
        std::copy(info.dim_order().begin(), info.dim_order().end(), order.begin());
        impl = std::make_unique<TensorImpl>(info.scalar_type(), rank, sizes.data(), data, order.data());
        return true;
    }

    bool set(const void *source, size_t count, ScalarType type) const {
        if (bytes != count || impl->scalar_type() != type) return false;
        std::memcpy(data, source, bytes);
        return true;
    }

    bool matches(const Tensor &value, bool countCache) const {
        const auto actualSizes = value.sizes();
        const auto actualOrder = value.dim_order();
        const auto expectedSizes = impl->sizes();
        const auto expectedOrder = impl->dim_order();
        const bool sameType = bytes == value.nbytes() && impl->scalar_type() == value.scalar_type();
        const bool widenedCount = countCache && impl->scalar_type() == ScalarType::Long &&
            value.scalar_type() == ScalarType::Int &&
            bytes / sizeof(int64_t) == value.nbytes() / sizeof(int32_t);
        return (sameType || widenedCount) &&
            std::equal(actualSizes.begin(), actualSizes.end(), expectedSizes.begin(), expectedSizes.end()) &&
            std::equal(actualOrder.begin(), actualOrder.end(), expectedOrder.begin(), expectedOrder.end());
    }

    void assignCache(const Tensor &value) const {
        // Vela lowers the streaming frame-count outputs to int32. The exported
        // encoder keeps its original int64 count inputs.
        if (impl->scalar_type() == value.scalar_type()) {
            std::memcpy(data, value.const_data_ptr(), bytes);
        } else {
            const auto *source = value.const_data_ptr<int32_t>();
            std::copy_n(source, value.numel(), static_cast<int64_t *>(data));
        }
    }
};

struct Method {
    const char *name;
    std::vector<Input> inputs;
    std::vector<EValue> arguments;

    int load(unsigned inputCount, unsigned outputCount, unsigned index) {
        auto meta = module->method_meta(name);
        if (!meta.ok()) return runtimeFailure(meta.error());
        if (meta->num_inputs() != inputCount || meta->num_outputs() != outputCount ||
            meta->num_memory_planned_buffers() != 1) return -11;
        auto plan = meta->memory_planned_buffer_size(0);
        if (!plan.ok()) return runtimeFailure(plan.error());
        if (*plan < 0 || static_cast<uint64_t>(*plan) > UINT32_MAX) return -12;
        zipformer_planned_bytes[index] = static_cast<uint32_t>(*plan);
        if (zipformer_planned_bytes[index] > sizeof(plannedStorage)) return -12;

        inputs.resize(inputCount);
        arguments.reserve(inputCount);
        for (unsigned i = 0; i < inputCount; ++i) {
            auto info = meta->input_tensor_meta(i);
            if (!info.ok()) return runtimeFailure(info.error());
            if (!inputs[i].initialize(*info)) return -13;
            arguments.emplace_back(Tensor(inputs[i].impl.get()));
        }
        const Error status = module->load_method(name, &allocator);
        return status == Error::Ok ? 0 : runtimeFailure(status);
    }

    int run(float *output, size_t elements, MethodTiming *timing, bool updateCache = false) {
        const uint32_t kernelStart = timing ? osKernelGetTickCount() : 0;
        const uint32_t start = timing ? osKernelGetSysTimerCount() : 0;
        auto result = module->execute(name, arguments);
        if (timing) {
            timing->ticks = osKernelGetSysTimerCount() - start;
            timing->kernelTicks = osKernelGetTickCount() - kernelStart;
        }
        if (!result.ok()) return runtimeFailure(result.error());
        const size_t expected = updateCache ? 1 + cacheCount : 1;
        if (result->size() != expected || !result->front().isTensor()) return -14;
        const auto first = result->front().toTensor();
        if (first.scalar_type() != ScalarType::Float || first.nbytes() != elements * sizeof(float)) return -15;
        for (unsigned i = 1; i < expected; ++i) {
            if (!(*result)[i].isTensor()) return -16;
            if (!inputs[i].matches((*result)[i].toTensor(), i <= integerCacheCount)) return -17;
        }
        std::memcpy(output, first.const_data_ptr<float>(), first.nbytes());
        for (unsigned i = 1; i < expected; ++i) {
            inputs[i].assignCache((*result)[i].toTensor());
        }
        return 0;
    }
};

Method encoder{"encoder", {}, {}};
Method predictor{"predictor", {}, {}};
Method joiner{"joiner", {}, {}};

}  // namespace

int initializeNetwork() {
    if (model_pte_size != MODEL_PTE_SIZE_BYTES || (reinterpret_cast<uintptr_t>(model_pte) & 3U)) return -1;
    const int clockStatus = e8_flash_set_read_clock(readClockHz);
    if (clockStatus != 0) return clockStatus;
    zipformer_model_crc = modelCrc(model_pte, model_pte_size);
    if (zipformer_model_crc != MODEL_PTE_CRC32) return -2;
    zipformer_model_verified = 1;
    module = arm::embedded::initialize_runtime(model_pte, model_pte_size,
                                               methodStorage, sizeof(methodStorage),
                                               tempStorage, sizeof(tempStorage));
    if (!module) return -3;
    int status = encoder.load(1 + cacheCount, 1 + cacheCount, 0);
    if (!status) status = predictor.load(1, 1, 1);
    if (!status) status = joiner.load(2, 1, 2);
    if (status) return status;
    zipformer_input_bytes = static_cast<uint32_t>(inputUsed);
    resetEncoder();
    return 0;
}

void resetEncoder() {
    for (size_t i = 1; i < encoder.inputs.size(); ++i) {
        std::memset(encoder.inputs[i].data, 0, encoder.inputs[i].bytes);
    }
}

int encode(const float *features, float *frames, MethodTiming *timing) {
    if (!encoder.inputs.front().set(features, encoderFeatureCount * sizeof(float), ScalarType::Float)) return -18;
    return encoder.run(frames, encoderFrames * encoderWidth, timing, true);
}

int predict(const int32_t *context, float *embedding, MethodTiming *timing) {
    if (!predictor.inputs.front().set(context, predictorContext * sizeof(int32_t), ScalarType::Int)) return -19;
    return predictor.run(embedding, predictorWidth, timing);
}

int join(const float *frame, const float *prediction, float *logits, MethodTiming *timing) {
    if (!joiner.inputs[0].set(frame, encoderWidth * sizeof(float), ScalarType::Float) ||
        !joiner.inputs[1].set(prediction, predictorWidth * sizeof(float), ScalarType::Float)) return -20;
    return joiner.run(logits, vocabulary, timing);
}

}  // namespace zipformer
