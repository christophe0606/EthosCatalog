// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "retinaface_model.hpp"

#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "model_pte.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

extern "C" int e8_flash_set_read_clock(uint32_t hz);
extern "C" uint32_t GetSystemAXIClock(void);

struct RetinaFaceModel {
    arm::embedded::EmbeddedModule* module;
    executorch::aten::ScalarType input_type;
    int8_t input_lookup[256];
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

bool initialize_quantized_input(RetinaFaceModel& model)
{
    const auto scale = model.module->get("forward_input0_scale");
    const auto zero = model.module->get("forward_input0_zp");
    const auto min = model.module->get("forward_input0_quant_min");
    const auto max = model.module->get("forward_input0_quant_max");
    if (!scale.ok() || !scale->isDouble() || !zero.ok() || !zero->isInt() ||
        !min.ok() || !min->isInt() || !max.ok() || !max->isInt()) return false;
    const auto low = min->toInt();
    const auto high = max->toInt();
    const auto zero_point = zero->toInt();
    const float multiplier = 1.0f / static_cast<float>(scale->toDouble());
    if (low < std::numeric_limits<int8_t>::min() || high > std::numeric_limits<int8_t>::max() ||
        low > zero_point || zero_point > high || !(multiplier > 0.0f) ||
        multiplier > std::numeric_limits<float>::max() / 255.0f) return false;
    for (unsigned value = 0; value < std::size(model.input_lookup); ++value) {
        const float quantized = std::nearbyint(static_cast<float>(value) * multiplier) +
                                static_cast<float>(zero_point);
        model.input_lookup[value] = static_cast<int8_t>(
            std::clamp(quantized, static_cast<float>(low), static_cast<float>(high)));
    }
    return true;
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
    const auto input_meta = meta->input_tensor_meta(0);
    if (!input_meta.ok()) return -406;
    const auto sizes = input_meta->sizes();
    if (sizes.size() != 4 || sizes[0] != 1 || sizes[1] != RETINAFACE_EDGE ||
        sizes[2] != RETINAFACE_EDGE || sizes[3] != 3) return -406;
    model.input_type = input_meta->scalar_type();
    if (model.input_type != ScalarType::Float &&
        (model.input_type != ScalarType::Char || !initialize_quantized_input(model))) return -406;
    const auto status = model.module->load_method(method_name, &planned_arena);
    if (status != Error::Ok) return -static_cast<int>(status);
    *loaded = &model;
    return 0;
}

void retinaface_prepare_input(const RetinaFaceModel* runtime, const uint16_t* pixels,
                             RetinaFaceInput* input)
{
    if (runtime->input_type == ScalarType::Float) {
        retinaface_rgb_input(pixels, input->rgb);
        return;
    }
    const auto* lookup = runtime->input_lookup;
    for (unsigned i = 0; i < RETINAFACE_PIXELS; ++i) {
        const unsigned pixel = pixels[i];
        const unsigned red = pixel >> 11;
        const unsigned green = (pixel >> 5) & 63U;
        const unsigned blue = pixel & 31U;
        input->quantized_rgb[3 * i] = lookup[(red << 3) | (red >> 2)];
        input->quantized_rgb[3 * i + 1] = lookup[(green << 2) | (green >> 4)];
        input->quantized_rgb[3 * i + 2] = lookup[(blue << 3) | (blue >> 2)];
    }
}

int retinaface_forward(RetinaFaceModel* runtime, RetinaFaceInput* input, RetinaFaceHead* heads,
                       uint32_t* invocation_ticks)
{
    std::array<TensorImpl::SizesType, 4> shape{1, RETINAFACE_EDGE, RETINAFACE_EDGE, 3};
    std::array<TensorImpl::DimOrderType, 4> order{0, 1, 2, 3};
    void* data = runtime->input_type == ScalarType::Float ? static_cast<void*>(input->rgb)
                                                         : static_cast<void*>(input->quantized_rgb);
    TensorImpl tensor(runtime->input_type, shape.size(), shape.data(), data, order.data());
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
