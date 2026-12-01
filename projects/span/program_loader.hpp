// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <executorch/runtime/core/data_loader.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace span {
// CPU kernels repeatedly read tensor shapes from the Program FlatBuffer.
// The supplied PTE must store its delegates in separate segments.
std::unique_ptr<executorch::runtime::DataLoader> make_program_loader(
    const uint8_t *model, size_t model_size, size_t &program_size);
}
