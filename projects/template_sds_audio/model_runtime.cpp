// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "embedded_runtime.hpp"
#include "model_pte.h"

namespace {
// Keep writable Ethos tensors and runtime storage in NPU-visible SRAM0.
alignas(32) uint8_t methodPool[APP_METHOD_POOL_SIZE]
    __attribute__((section(APP_POOL_SECTION)));
alignas(32) uint8_t tempPool[APP_TEMP_POOL_SIZE]
    __attribute__((section(APP_POOL_SECTION)));
} // namespace

AudioEmbeddedModule *hardware_load_model() {
  auto *module = arm::embedded::initialize_runtime(
      model_pte, model_pte_size, methodPool, sizeof(methodPool), tempPool,
      sizeof(tempPool));
  if (!module ||
      module->load_method("forward") != executorch::runtime::Error::Ok)
    return nullptr;
  return module;
}
