// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "OcriaMethodRuntime.hpp"

#include "arm_embedded_module.hpp"
#include "ocria_image.hpp"

#include <algorithm>
#include <cstring>

// ExecuTorch and CMSIS Stream define conflicting global event/log enums.
// Keep the ExecuTorch implementation in this translation unit.
namespace ocria {
namespace {

using executorch::aten::ScalarType;
using executorch::aten::TensorImpl;
using Shape = std::array<TensorImpl::SizesType, 4>;
using Order = std::array<TensorImpl::DimOrderType, 4>;
using Strides = std::array<TensorImpl::StridesType, 4>;

constexpr Shape detectInput{1, 3, image_edge, image_edge};
constexpr Shape recognizeInput{1, 1, line_height, line_width};
constexpr Shape detectOutput{1, 1, mask_edge, mask_edge};
constexpr std::array<TensorImpl::SizesType, 3> recognizeOutput{1, token_classes,
                                                               token_steps};
constexpr Order detectOrder{2, 0, 3, 1};
constexpr Order identity4{0, 1, 2, 3};
constexpr std::array<TensorImpl::DimOrderType, 3> identity3{0, 1, 2};

// The stride of logical channel C is one for the interleaved detector input.
constexpr Strides detectStrides{3 * image_edge, 1, 3 * image_edge, 3};
constexpr Strides recognizeStrides{line_height * line_width,
                                   line_height *line_width, line_width, 1};
constexpr size_t scoreCount = token_classes * token_steps;
static_assert(mask_pixels <= scoreCount);
static_assert(scoreCount <= 3 * image_pixels);

template <typename Tensor, size_t Rank>
bool matches(const Tensor &tensor,
             const std::array<TensorImpl::SizesType, Rank> &shape,
             const std::array<TensorImpl::DimOrderType, Rank> &order) {
  return tensor.scalar_type() == ScalarType::Float &&
         tensor.sizes().size() == Rank && tensor.dim_order().size() == Rank &&
         std::equal(shape.begin(), shape.end(), tensor.sizes().begin()) &&
         std::equal(order.begin(), order.end(), tensor.dim_order().begin());
}

size_t outputCount(bool detect) { return detect ? mask_pixels : scoreCount; }

template <typename Tensor>
bool matchesOutput(const Tensor &tensor, bool detect) {
  return tensor.nbytes() == outputCount(detect) * sizeof(float) &&
         (detect ? matches(tensor, detectOutput, identity4)
                 : matches(tensor, recognizeOutput, identity3));
}

} // namespace

/** Own the writable arrays borrowed by the method's input TensorImpl. */
struct MethodRuntime {
  OcriaEmbeddedModule &module;
  const std::string name;
  const bool detect;
  float *const staging;
  Shape shape;
  Order order;
  Strides strides;
  TensorImpl input;

  MethodRuntime(OcriaEmbeddedModule &module, const char *name, bool detect,
                float *staging)
      : module(module), name(name), detect(detect), staging(staging),
        shape(detect ? detectInput : recognizeInput),
        order(detect ? detectOrder : identity4),
        strides(detect ? detectStrides : recognizeStrides),
        input(ScalarType::Float, shape.size(), shape.data(), staging,
              order.data(), strides.data()) {}
};

void MethodRuntimeDeleter::operator()(MethodRuntime *runtime) const {
  delete runtime;
}

MethodRuntimePtr makeMethodRuntime(OcriaEmbeddedModule &module, float *input,
                                   unsigned method) {
  if (method > 1)
    return {};
  const bool detect = method == 0;
  const char *name = detect ? "detect" : "recognize";
  if (!module.is_method_loaded(name))
    return {};

  const auto meta = module.method_meta(name);
  if (!meta.ok() || meta->num_inputs() != 1 || meta->num_outputs() != 1)
    return {};

  const auto inputMeta = meta->input_tensor_meta(0);
  const auto outputMeta = meta->output_tensor_meta(0);
  const auto &shape = detect ? detectInput : recognizeInput;
  const auto &order = detect ? detectOrder : identity4;
  if (!inputMeta.ok() || !outputMeta.ok() ||
      !matches(inputMeta.get(), shape, order) ||
      !matchesOutput(outputMeta.get(), detect))
    return {};

  return MethodRuntimePtr(new (std::nothrow)
                              MethodRuntime(module, name, detect, input));
}

bool executeMethod(MethodRuntime &runtime) {
  const auto result = runtime.module.execute(
      runtime.name, EValue(executorch::aten::Tensor(&runtime.input)));
  if (!result.ok() || result->size() != 1 || !result->front().isTensor())
    return false;

  const auto output = result->front().toTensor();
  if (!matchesOutput(output, runtime.detect))
    return false;
  TensorImpl::StridesType stride = 1;
  const auto strides = output.strides();
  const auto sizes = output.sizes();
  if (strides.size() != sizes.size())
    return false;
  for (size_t axis = sizes.size(); axis != 0; --axis) {
    if (strides[axis - 1] != stride)
      return false;
    stride *= sizes[axis - 1];
  }
  const auto *data = output.const_data_ptr<float>();
  if (!data)
    return false;

  // Check float finiteness by bits so fast-math cannot remove the check.
  static_assert(sizeof(float) == sizeof(uint32_t));
  const size_t count = outputCount(runtime.detect);
  for (size_t i = 0; i < count; ++i) {
    uint32_t bits;
    std::memcpy(&bits, data + i, sizeof(bits));
    if ((bits & 0x7f800000U) == 0x7f800000U)
      return false;
  }
  // Stage the result for the CPU node before this method runs again.
  std::memmove(runtime.staging, data, count * sizeof(float));
  return true;
}

} // namespace ocria
