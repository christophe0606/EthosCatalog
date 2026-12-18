// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

// ExecuTorch and CMSIS Stream headers define conflicting event and log enums.
#define SDS_AUDIO_INVERSION_BACKEND_ONLY
#include "EthosInversion.hpp"
#include "arm_embedded_module.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace {
using arm::embedded::EmbeddedModule;
using executorch::aten::ScalarType;
using executorch::aten::Tensor;
using executorch::aten::TensorImpl;
using executorch::runtime::Error;
using executorch::runtime::EValue;

constexpr size_t sampleCount = 80;
constexpr std::array<TensorImpl::SizesType, 4> shape{1, 1, sampleCount, 1};
constexpr std::array<TensorImpl::DimOrderType, 4> order{0, 1, 2, 3};
constexpr std::array<TensorImpl::StridesType, 4> contiguous{sampleCount,
                                                            sampleCount, 1, 1};

template <typename TensorInfo> bool matches(const TensorInfo &tensor) {
  const auto sizes = tensor.sizes();
  const auto dimOrder = tensor.dim_order();
  return tensor.scalar_type() == ScalarType::Char &&
         tensor.nbytes() == sampleCount && sizes.size() == shape.size() &&
         dimOrder.size() == order.size() &&
         std::equal(shape.begin(), shape.end(), sizes.begin()) &&
         std::equal(order.begin(), order.end(), dimOrder.begin());
}

/** @brief Round 127 * pcm / 32768 to nearest even within the int8 model range.
 */
int8_t quantize(int16_t pcm) {
  const int32_t scaled = int32_t{pcm} * 127;
  const int32_t magnitude = scaled < 0 ? -scaled : scaled;
  int32_t code = magnitude / 32768;
  const int32_t remainder = magnitude % 32768;
  if (remainder > 16384 || (remainder == 16384 && (code % 2)))
    ++code;
  // An int16 PCM sample maps into [-127, 127], including both endpoints.
  return static_cast<int8_t>(scaled < 0 ? -code : code);
}

/** @brief Convert one returned code using output scale 1/127 and zero point
 * -128. */
int16_t toQ14(int8_t code) {
  const int32_t q14 = ((int32_t{code} + 128) * 16384 + 63) / 127;
  return static_cast<int16_t>(std::min<int32_t>(INT16_MAX, q14));
}
} // namespace

bool sds_audio_inversion_init(void *module) {
  auto &model = *static_cast<EmbeddedModule *>(module);
  const auto meta = model.method_meta("forward");
  if (!meta.ok() || meta->num_inputs() != 1 || meta->num_outputs() != 1)
    return false;
  const auto input = meta->input_tensor_meta(0);
  const auto output = meta->output_tensor_meta(0);
  return input.ok() && output.ok() && matches(input.get()) &&
         matches(output.get()) && model.load_method("forward") == Error::Ok;
}

bool sds_audio_inversion_forward(void *module, const int16_t *pcm,
                                 void *output) {
  alignas(32) int8_t codes[sampleCount];
  std::transform(pcm, pcm + sampleCount, codes, quantize);
  // TensorImpl borrows writable layout arrays and the staging data for this
  // call.
  auto inputShape = shape;
  auto inputOrder = order;
  auto inputStrides = contiguous;
  TensorImpl impl(ScalarType::Char, inputShape.size(), inputShape.data(), codes,
                  inputOrder.data(), inputStrides.data());
  auto &model = *static_cast<EmbeddedModule *>(module);
  const auto result = model.forward(EValue(Tensor(&impl)));
  if (!result.ok() || result->size() != 1 || !result->front().isTensor())
    return false;
  const auto tensor = result->front().toTensor();
  if (!matches(tensor))
    return false;
  const auto strides = tensor.strides();
  if (strides.size() != contiguous.size() ||
      !std::equal(contiguous.begin(), contiguous.end(), strides.begin()))
    return false;
  const auto *samples = tensor.const_data_ptr<int8_t>();
  if (!samples)
    return false;

  // Copy before returning to the event worker, since another invocation can
  // overwrite the runtime's output arena. The pool stores opaque bytes.
  auto *bytes = static_cast<unsigned char *>(output);
  for (size_t i = 0; i < sampleCount; ++i) {
    const int16_t sample = toQ14(samples[i]);
    std::memcpy(bytes + i * sizeof(sample), &sample, sizeof(sample));
  }
  return true;
}
