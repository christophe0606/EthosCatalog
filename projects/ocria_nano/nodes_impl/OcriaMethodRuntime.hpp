// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hardware_params.h"

#include <memory>

namespace ocria {

struct MethodRuntime;

struct MethodRuntimeDeleter {
  void operator()(MethodRuntime *runtime) const;
};

using MethodRuntimePtr = std::unique_ptr<MethodRuntime, MethodRuntimeDeleter>;

/** Validate a cached method and create its persistent input descriptor. */
MethodRuntimePtr makeMethodRuntime(OcriaEmbeddedModule &module, float *input,
                                   unsigned method);

/** Execute the method and copy the validated output back to the float staging.
 */
bool executeMethod(MethodRuntime &runtime);

} // namespace ocria
