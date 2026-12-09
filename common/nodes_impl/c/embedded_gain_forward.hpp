// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace arm::embedded {
class EmbeddedModule;

// Run a float, single-output gain network on NPU-visible input.
int gain_forward(EmbeddedModule *module, float *input, float *output,
                 size_t count, uint32_t *forward_ticks = nullptr);
}
