// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "embedded_runtime.hpp"
#include "model_pte.h"

namespace {
// Keep writable Ethos buffers in the SRAM0 AXI aperture used by the benchmark.
alignas(32) uint8_t methodPool[32 * 1024]
    __attribute__((section(APP_POOL_SECTION)));
alignas(32) uint8_t tempPool[2 * 1024 * 1024]
    __attribute__((section(APP_POOL_SECTION)));
// The graph stages every result before the next method runs. All supported
// PTEs have stateless methods with no initialized or persistent tensors in
// the planned buffer, so both methods can use the same activation storage.
alignas(32) uint8_t activationArena[393120]
    __attribute__((section(APP_POOL_SECTION)));

/** Keep each loaded method's allocator and backing span alive until reset. */
struct PlannedMethod {
  const char *name;
  Span<uint8_t> storage;
  HierarchicalAllocator allocator;

  PlannedMethod(const char *methodName, uint8_t *buffer, size_t size)
      : name(methodName), storage(buffer, size),
        allocator(Span<Span<uint8_t>>(&storage, 1)) {}
};

/** Verify the selected model before loading either method. */
uint32_t model_crc32() {
  uint32_t crc = 0xffffffffU;
  for (size_t i = 0; i < model_pte_size; ++i) {
    crc ^= model_pte[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}
} // namespace

bool ocria_demo_model_init(HardwareParams *hardware) {
  if (model_pte_size != MODEL_PTE_SIZE_BYTES)
    return false;
  hardware->stats->modelCrc = model_crc32();
  if (hardware->stats->modelCrc != MODEL_PTE_CRC32)
    return false;
  auto *module = arm::embedded::initialize_runtime(
      model_pte, model_pte_size, methodPool, sizeof(methodPool), tempPool,
      sizeof(tempPool));
  if (!module)
    return false;

  // Keep each method's allocator descriptor alive. The event graph invokes
  // the methods serially and copies results out of their common arena.
  static PlannedMethod methods[]{
      {"detect", activationArena, sizeof(activationArena)},
      {"recognize", activationArena, sizeof(activationArena)},
  };
  for (auto &method : methods) {
    const auto meta = module->method_meta(method.name);
    if (!meta.ok() || meta->num_memory_planned_buffers() != 1)
      return false;
    const auto bytes = meta->memory_planned_buffer_size(0);
    if (!bytes.ok() || bytes.get() <= 0 ||
        static_cast<size_t>(bytes.get()) > method.storage.size() ||
        module->load_method(method.name, &method.allocator) != Error::Ok)
      return false;
  }
  hardware->module = module;
  return true;
}
