// SPDX-License-Identifier: Apache-2.0
#include "embedded_gain_forward.hpp"

#include "arm_embedded_module.hpp"
#include "cmsis_os2.h"
#include <array>
#include <cstring>

namespace arm::embedded {
int gain_forward(EmbeddedModule *module, float *input, float *output,
                 size_t count, uint32_t *forward_ticks)
{
    using namespace executorch::aten;
    if (!module || !input || !output || !count) return -400;
    std::array<SizesType, 4> sizes{1, 1, static_cast<SizesType>(count), 1};
    std::array<DimOrderType, 4> order{0, 1, 2, 3};
    TensorImpl impl(ScalarType::Float, sizes.size(), sizes.data(), input, order.data());
    Tensor tensor(&impl);
    uint32_t start = osKernelGetSysTimerCount();
    auto result = module->forward(tensor);
    if (forward_ticks) *forward_ticks = osKernelGetSysTimerCount() - start;
    if (!result.ok() || result->size() != 1 || !result->front().isTensor()) return -401;
    Tensor out = result->front().toTensor();
    if (out.scalar_type() != ScalarType::Float || out.numel() != count) return -402;
    std::memcpy(output, out.const_data_ptr<float>(), count * sizeof(float));
    return 0;
}
}
