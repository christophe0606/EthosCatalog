// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "retinaface_model.hpp"

#include "embedded_runtime.hpp"
#include "model_pte.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

struct RetinaFaceModel {
  arm::embedded::EmbeddedModule *module;
#if !RETINAFACE_FLOAT_INPUT
  int8_t input_lookup[3][256];
#endif
};

namespace {
using namespace executorch::aten;
using namespace executorch::runtime;
constexpr unsigned output_count = 2 * RETINAFACE_HEAD_COUNT;
constexpr char method_name[] = "forward";
constexpr int means[]{104, 117, 123};
#if RETINAFACE_FLOAT_INPUT
constexpr auto input_type = ScalarType::Float;
#else
constexpr auto input_type = ScalarType::Char;
#endif

// ExecuTorch needs the compiled arena and delegate scratch as distinct buffers.
alignas(32) uint8_t method_pool[8 * 1024];
alignas(32) uint8_t temp_pool[RETINAFACE_SCRATCH_BYTES]
    __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t planned_pool[RETINAFACE_PLANNED_BYTES]
    __attribute__((section(".bss.ai_pool")));
Span<uint8_t> planned_buffer(planned_pool, sizeof(planned_pool));
HierarchicalAllocator planned_arena(Span<Span<uint8_t>>(&planned_buffer, 1));
RetinaFaceModel model;

uint32_t crc32(const unsigned char *data, size_t bytes) {
  uint32_t crc = 0xffffffffU;
  for (size_t i = 0; i < bytes; ++i) {
    crc ^= data[i];
    for (unsigned bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
  }
  return ~crc;
}

bool output_shape(const Tensor &tensor, unsigned edge, unsigned channels) {
  return tensor.scalar_type() == ScalarType::Float && tensor.dim() == 4 &&
         tensor.size(0) == 1 && tensor.size(1) == edge &&
         tensor.size(2) == edge && tensor.size(3) == channels;
}

#if !RETINAFACE_FLOAT_INPUT
bool initialize_quantized_input(RetinaFaceModel &runtime) {
  const auto scale = runtime.module->get("forward_input0_scale");
  const auto zero = runtime.module->get("forward_input0_zp");
  const auto min = runtime.module->get("forward_input0_quant_min");
  const auto max = runtime.module->get("forward_input0_quant_max");
  if (!scale.ok() || !scale->isDouble() || !zero.ok() || !zero->isInt() ||
      !min.ok() || !min->isInt() || !max.ok() || !max->isInt()) {
    return false;
  }
  const auto low = min->toInt();
  const auto high = max->toInt();
  const auto zero_point = zero->toInt();
  const float multiplier = 1.0f / static_cast<float>(scale->toDouble());
  if (low < -128 || high > 127 || low > zero_point || zero_point > high ||
      !(multiplier > 0.0f)) {
    return false;
  }
  // Channel means differ, so use a lookup row for each channel.
  for (unsigned channel = 0; channel < 3; ++channel) {
    for (int value = 0; value < 256; ++value) {
      const float quantized =
          std::nearbyint(static_cast<float>(value - means[channel]) *
                         multiplier) +
          static_cast<float>(zero_point);
      runtime.input_lookup[channel][value] = static_cast<int8_t>(std::clamp(
          quantized, static_cast<float>(low), static_cast<float>(high)));
    }
  }
  return true;
}
#endif
} // namespace

extern "C" {
volatile uint32_t retinaface_model_crc32, retinaface_model_verified;
volatile uint32_t retinaface_method_peak, retinaface_temp_peak;
}

int retinaface_load(RetinaFaceModel **loaded) {
  if (model_pte_size != MODEL_PTE_SIZE_BYTES)
    return -311;
  retinaface_model_crc32 = crc32(model_pte, model_pte_size);
  if (retinaface_model_crc32 != MODEL_PTE_CRC32)
    return -312;
  retinaface_model_verified = 1;
  model.module = arm::embedded::initialize_runtime(
      model_pte, model_pte_size, method_pool, sizeof(method_pool), temp_pool,
      sizeof(temp_pool));
  if (!model.module)
    return -400;
  const auto meta = model.module->method_meta(method_name);
  if (!meta.ok() || meta->num_inputs() != 1 ||
      meta->num_outputs() != output_count ||
      meta->num_memory_planned_buffers() != 1)
    return -401;
  const auto planned_bytes = meta->memory_planned_buffer_size(0);
  if (!planned_bytes.ok() ||
      static_cast<size_t>(planned_bytes.get()) > sizeof(planned_pool)) {
    return -402;
  }
  const auto input_meta = meta->input_tensor_meta(0);
  if (!input_meta.ok() || input_meta->scalar_type() != input_type)
    return -406;
  const auto sizes = input_meta->sizes();
  if (sizes.size() != 4 || sizes[0] != 1 || sizes[1] != RETINAFACE_EDGE ||
      sizes[2] != RETINAFACE_EDGE || sizes[3] != 3)
    return -406;
#if !RETINAFACE_FLOAT_INPUT
  if (!initialize_quantized_input(model))
    return -407;
#endif
  const auto status = model.module->load_method(method_name, &planned_arena);
  if (status != Error::Ok)
    return -static_cast<int>(status);
  *loaded = &model;
  return 0;
}

void retinaface_prepare_input(const RetinaFaceModel *runtime,
                              const uint16_t *pixels, RetinaFaceInput *input) {
  for (unsigned i = 0; i < RETINAFACE_PIXELS; ++i) {
    const unsigned pixel = pixels[i];
    const unsigned red = pixel >> 11;
    const unsigned green = (pixel >> 5) & 63U;
    const unsigned blue = pixel & 31U;
    const int bgr[]{static_cast<int>((blue << 3) | (blue >> 2)),
                    static_cast<int>((green << 2) | (green >> 4)),
                    static_cast<int>((red << 3) | (red >> 2))};
    for (unsigned channel = 0; channel < 3; ++channel) {
#if RETINAFACE_FLOAT_INPUT
      (void)runtime;
      input->pixels[3 * i + channel] =
          static_cast<float>(bgr[channel] - means[channel]);
#else
      input->pixels[3 * i + channel] =
          runtime->input_lookup[channel][bgr[channel]];
#endif
    }
  }
}

int retinaface_forward(RetinaFaceModel *runtime, RetinaFaceInput *input,
                       RetinaFaceHead *heads, RetinaFaceClock clock,
                       uint32_t *invocation_ticks) {
  std::array<TensorImpl::SizesType, 4> shape{1, RETINAFACE_EDGE,
                                             RETINAFACE_EDGE, 3};
  std::array<TensorImpl::DimOrderType, 4> order{0, 1, 2, 3};
  TensorImpl tensor(input_type, shape.size(), shape.data(), input->pixels,
                    order.data());
  const std::vector<EValue> arguments{EValue(Tensor(&tensor))};
  const bool timed = clock && invocation_ticks;
  const uint32_t start = timed ? clock() : 0;
  const auto result = runtime->module->execute(method_name, arguments);
  if (timed)
    *invocation_ticks = clock() - start;
  if (!result.ok())
    return -static_cast<int>(result.error());
  const auto usage = arm::embedded::runtime_memory_usage();
  retinaface_method_peak = usage.method_peak;
  retinaface_temp_peak = usage.temp_peak;
  if (result->size() != output_count)
    return -403;
  for (unsigned level = 0; level < RETINAFACE_HEAD_COUNT; ++level) {
    const auto &logits = (*result)[2 * level];
    const auto &deltas = (*result)[2 * level + 1];
    const unsigned edge = 40U >> level;
    if (!logits.isTensor() || !deltas.isTensor() ||
        !output_shape(logits.toTensor(), edge, 4) ||
        !output_shape(deltas.toTensor(), edge, 8)) {
      return -404;
    }
    heads[level] = {logits.toTensor().const_data_ptr<float>(),
                    deltas.toTensor().const_data_ptr<float>()};
  }
  return 0;
}
