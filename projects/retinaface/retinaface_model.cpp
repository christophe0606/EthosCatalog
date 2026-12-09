// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "retinaface_model.hpp"

#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "model_pte.h"

#include <array>
#include <vector>

extern "C" int e8_flash_set_read_clock(uint32_t hz);
extern "C" uint32_t GetSystemAXIClock(void);

struct RetinaFaceModel {
    arm::embedded::EmbeddedModule* module;
};

namespace {
using namespace executorch::aten;
using namespace executorch::runtime;
constexpr unsigned output_count = 2 * RETINAFACE_HEAD_COUNT;
constexpr char method_name[] = "forward";
alignas(32) uint8_t method_pool[96 * 1024];
alignas(32) uint8_t temp_pool[3840 * 1024] __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t planned_pool[512 * 1024] __attribute__((section(".bss.retinaface_app")));
Span<uint8_t> planned_buffer(planned_pool, sizeof(planned_pool));
HierarchicalAllocator planned_arena(Span<Span<uint8_t>>(&planned_buffer, 1));
RetinaFaceModel model;

uint32_t crc32(const uint8_t* data, size_t bytes)
{
    uint32_t table[256];
    for (unsigned entry = 0; entry < 256; ++entry) {
        uint32_t crc = entry;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
        }
        table[entry] = crc;
    }
    uint32_t crc = 0xffffffffU;
    for (size_t i = 0; i < bytes; ++i) {
        crc = (crc >> 8) ^ table[(crc ^ data[i]) & 0xffU];
    }
    return ~crc;
}

bool output_shape(const Tensor& tensor, unsigned edge, unsigned channels)
{
    return tensor.scalar_type() == ScalarType::Float && tensor.dim() == 4 &&
           tensor.size(0) == 1 && tensor.size(1) == edge &&
           tensor.size(2) == edge && tensor.size(3) == channels;
}
}

extern "C" {
volatile uint32_t retinaface_model_crc32, retinaface_model_verified;
volatile uint32_t retinaface_ospi_hz, retinaface_axi_hz;
volatile uint32_t retinaface_method_peak, retinaface_temp_peak;
}

int retinaface_load(RetinaFaceModel** loaded)
{
    constexpr uint32_t clock = 100'000'000;
    if (e8_flash_set_read_clock(clock)) return -433;
    retinaface_ospi_hz = clock;
    retinaface_axi_hz = GetSystemAXIClock();
    if (model_pte_size != MODEL_PTE_SIZE_BYTES) return -311;
    retinaface_model_crc32 = crc32(model_pte, model_pte_size);
    if (retinaface_model_crc32 != MODEL_PTE_CRC32) return -312;
    retinaface_model_verified = 1;
    model.module = arm::embedded::initialize_runtime(model_pte, model_pte_size,
        method_pool, sizeof(method_pool), temp_pool, sizeof(temp_pool));
    if (!model.module) return -400;
    const auto meta = model.module->method_meta(method_name);
    if (!meta.ok() || meta->num_inputs() != 1 || meta->num_outputs() != output_count ||
        meta->num_memory_planned_buffers() != 1) return -401;
    const auto planned_bytes = meta->memory_planned_buffer_size(0);
    if (!planned_bytes.ok() || static_cast<size_t>(planned_bytes.get()) > sizeof(planned_pool)) {
        return -402;
    }
    const auto status = model.module->load_method(method_name, &planned_arena);
    if (status != Error::Ok) return -static_cast<int>(status);
    *loaded = &model;
    return 0;
}

int retinaface_forward(RetinaFaceModel* runtime, float* input, RetinaFaceHead* heads,
                       uint32_t* invocation_ticks)
{
    std::array<TensorImpl::SizesType, 4> shape{1, RETINAFACE_EDGE, RETINAFACE_EDGE, 3};
    std::array<TensorImpl::DimOrderType, 4> order{0, 1, 2, 3};
    TensorImpl tensor(ScalarType::Float, shape.size(), shape.data(), input, order.data());
    const std::vector<EValue> arguments{EValue(Tensor(&tensor))};
    const uint32_t start = invocation_ticks ? osKernelGetSysTimerCount() : 0;
    const auto result = runtime->module->execute(method_name, arguments);
    if (invocation_ticks) *invocation_ticks = osKernelGetSysTimerCount() - start;
    if (!result.ok()) return -static_cast<int>(result.error());
    const auto usage = arm::embedded::runtime_memory_usage();
    retinaface_method_peak = usage.method_peak;
    retinaface_temp_peak = usage.temp_peak;
    if (result->size() != output_count) return -403;
    for (unsigned level = 0; level < RETINAFACE_HEAD_COUNT; ++level) {
        const auto& logits = (*result)[2 * level];
        const auto& deltas = (*result)[2 * level + 1];
        const unsigned edge = 10U << level;
        if (!logits.isTensor() || !deltas.isTensor() ||
            !output_shape(logits.toTensor(), edge, 4) || !output_shape(deltas.toTensor(), edge, 8)) {
            return -404;
        }
        heads[level] = {logits.toTensor().const_data_ptr<float>(), deltas.toTensor().const_data_ptr<float>()};
    }
    return 0;
}
