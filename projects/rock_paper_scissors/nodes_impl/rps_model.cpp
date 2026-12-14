// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "rps_model.hpp"

#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "model_pte.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

struct RpsModel {
  arm::embedded::EmbeddedModule *module = nullptr;
};

namespace {
using namespace executorch::aten;
using namespace executorch::runtime;

constexpr size_t edge = RPS_IMAGE_EDGE;
constexpr size_t pixelsPerPlane = edge * edge;
constexpr int classCount = RPS_SCORE_COUNT;
constexpr float inputScale = 0.018649335950613022f;
constexpr int inputZeroPoint = -14;
constexpr float outputScale = 4.433094024658203f;
constexpr int outputZeroPoint = -128;
constexpr const char *labels[classCount] = {"PAPER", "ROCK", "SCISSORS",
                                            "UNKNOWN"};
constexpr char method[] = "forward";

alignas(32) uint8_t methodPool[128 * 1024]
    __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t tempPool[1280 * 1024]
    __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t plannedPool[150544]
    __attribute__((section(".bss.ai_pool")));
alignas(32) int8_t inputTensor[3 * pixelsPerPlane]
    __attribute__((section(".bss.ai_pool")));
Span<uint8_t> plannedBuffer{plannedPool, sizeof(plannedPool)};
HierarchicalAllocator arena{Span<Span<uint8_t>>(&plannedBuffer, 1)};
RpsModel loadedModel;

/** @brief Precompute the quantized value of each possible byte in each channel.
 */
auto makeInputLookup() {
  constexpr std::array<float, 3> mean{0.485f, 0.456f, 0.406f};
  constexpr std::array<float, 3> deviation{0.229f, 0.224f, 0.225f};
  std::array<std::array<int8_t, 256>, 3> lookup{};
  for (size_t channel = 0; channel < lookup.size(); ++channel) {
    for (size_t value = 0; value < lookup[channel].size(); ++value) {
      const float normalized =
          (static_cast<float>(value) * (1.0f / 255.0f) - mean[channel]) /
          deviation[channel];
      const float q = std::round(normalized / inputScale) + inputZeroPoint;
      lookup[channel][value] =
          static_cast<int8_t>(std::clamp(q, -128.0f, 127.0f));
    }
  }
  return lookup;
}
} // namespace

int rps_load(RpsModel *&model) {
  model = nullptr;
  auto *module = arm::embedded::initialize_runtime(
      model_pte, model_pte_size, methodPool, sizeof(methodPool), tempPool,
      sizeof(tempPool));
  if (!module)
    return -400;
  const auto meta = module->method_meta(method);
  if (!meta.ok() || meta->num_inputs() != 1 || meta->num_outputs() != 1 ||
      meta->num_memory_planned_buffers() != 1)
    return -401;
  const auto bytes = meta->memory_planned_buffer_size(0);
  if (!bytes.ok() || bytes.get() != sizeof(plannedPool))
    return -402;
  const auto input = meta->input_tensor_meta(0);
  const auto output = meta->output_tensor_meta(0);
  constexpr std::array<int32_t, 4> inputShape{1, 3, edge, edge};
  constexpr std::array<int32_t, 2> outputShape{1, classCount};
  constexpr std::array<uint8_t, 4> inputOrder{0, 1, 2, 3};
  if (!input.ok() || !output.ok() || input->scalar_type() != ScalarType::Char ||
      output->scalar_type() != ScalarType::Char ||
      !std::equal(input->sizes().begin(), input->sizes().end(),
                  inputShape.begin(), inputShape.end()) ||
      !std::equal(output->sizes().begin(), output->sizes().end(),
                  outputShape.begin(), outputShape.end()) ||
      !std::equal(input->dim_order().begin(), input->dim_order().end(),
                  inputOrder.begin(), inputOrder.end())) {
    return -403;
  }
  const auto status = module->load_method(method, &arena);
  if (status != Error::Ok)
    return -static_cast<int>(status);
  loadedModel.module = module;
  model = &loadedModel;
  return 0;
}

arm::embedded::EmbeddedModule &rps_module(RpsModel &model) {
  return *model.module;
}

void rps_prepare_input(const uint8_t *pixels, int8_t *input) {
  static const auto lookup = makeInputLookup();
  for (size_t pixel = 0; pixel < pixelsPerPlane; ++pixel) {
    input[pixel] = lookup[0][pixels[3 * pixel]];
    input[pixelsPerPlane + pixel] = lookup[1][pixels[3 * pixel + 1]];
    input[2 * pixelsPerPlane + pixel] = lookup[2][pixels[3 * pixel + 2]];
  }
}

int rps_forward(RpsModel &model, const int8_t *input, int8_t (&logits)[4],
                uint32_t *ticks) {
  TensorImpl::SizesType shape[]{1, 3, edge, edge};
  TensorImpl::DimOrderType order[]{0, 1, 2, 3};
  TensorImpl tensor(ScalarType::Char, 4, shape, const_cast<int8_t *>(input),
                    order);
  const uint32_t start = ticks ? osKernelGetSysTimerCount() : 0;
  const auto output = model.module->get(method, EValue(Tensor(&tensor)));
  if (ticks)
    *ticks = osKernelGetSysTimerCount() - start;
  if (!output.ok())
    return -static_cast<int>(output.error());
  if (!output->isTensor() ||
      output->toTensor().scalar_type() != ScalarType::Char ||
      output->toTensor().numel() != classCount)
    return -404;
  std::memcpy(logits, output->toTensor().const_data_ptr<int8_t>(),
              sizeof(logits));
  return 0;
}

void rps_format_outputs(const int8_t (&logits)[4], float *scores,
                        uint8_t *result, uint8_t *rawOutput) {
  const auto *best = std::max_element(std::begin(logits), std::end(logits));
  const auto bestIndex = static_cast<uint16_t>(best - logits);
  const float max = (static_cast<int>(*best) - outputZeroPoint) * outputScale;
  float sum = 0.0f;
  for (int i = 0; i < classCount; ++i) {
    const float dequantized =
        (static_cast<int>(logits[i]) - outputZeroPoint) * outputScale;
    scores[i] = std::exp(dequantized - max);
    sum += scores[i];
  }
  for (int i = 0; i < classCount; ++i)
    scores[i] /= sum;

  const char *label =
      scores[bestIndex] >= 0.15f ? labels[bestIndex] : labels[3];
  const float confidencePercent = scores[bestIndex] * 100.0f;
  std::memset(result, 0, RPS_RESULT_BYTES);
  std::memcpy(result, label, std::strlen(label));
  std::memcpy(result + 100, &bestIndex, sizeof(bestIndex));
  std::memcpy(result + 104, &confidencePercent, sizeof(confidencePercent));
  std::memset(rawOutput, 0, RPS_RAW_OUTPUT_BYTES);
  std::memcpy(rawOutput, logits, sizeof(logits));
}

int rps_classify(RpsModel &model, const uint8_t *pixels, float *scores,
                 uint8_t *result, uint8_t *rawOutput) {
  rps_prepare_input(pixels, inputTensor);
  int8_t logits[classCount];
  const int status = rps_forward(model, inputTensor, logits);
  if (!status)
    rps_format_outputs(logits, scores, result, rawOutput);
  return status;
}
