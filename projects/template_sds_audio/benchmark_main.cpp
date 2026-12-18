// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

#include "RTE_Components.h"
#include CMSIS_device_header

#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "main.h"
#include "model/benchmark_frames.hpp"
#include "model_pte.h"
#include "se_services_port.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
using namespace executorch::aten;
using executorch::runtime::Error;
using executorch::runtime::EValue;

constexpr unsigned warmups = 2;
constexpr unsigned runs = 11;
constexpr unsigned pool_size = 65536;
alignas(32) uint8_t method_pool[pool_size]
    __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t temp_pool[pool_size]
    __attribute__((section(".bss.ai_pool")));
alignas(32) int8_t input[benchmark::frame_size]
    __attribute__((section(".bss.ai_pool")));

struct Sample {
  uint32_t ticks;
  uint64_t cycles;
  uint64_t active;
  uint32_t delegates;
  uint32_t overflow;
};

struct Result {
  Sample samples[runs];
  int8_t output[benchmark::frame_size];
};

Result results[benchmark::fixtures.size()];

/** Verify the directly mapped PTE before initializing the runtime. */
uint32_t model_crc32() {
  uint32_t crc = UINT32_MAX;
  for (size_t i = 0; i < model_pte_size; ++i) {
    crc ^= model_pte[i];
    for (unsigned bit = 0; bit < 8; ++bit) {
      const uint32_t mask = 0U - (crc & 1U);
      crc = (crc >> 1) ^ (0xedb88320U & mask);
    }
  }
  return ~crc;
}

/** Time one invocation per sample and check the full output outside that
 * interval. */
int run_benchmark(arm::embedded::EmbeddedModule &module) {
  std::array<SizesType, 4> shape{1, 1, benchmark::frame_size, 1};
  std::array<DimOrderType, 4> order{0, 1, 2, 3};
  TensorImpl impl(ScalarType::Char, shape.size(), shape.data(), input,
                  order.data());
  const std::vector<EValue> arguments{Tensor(&impl)};
  for (size_t index = 0; index < benchmark::fixtures.size(); ++index) {
    const auto &fixture = benchmark::fixtures[index];
    auto &result = results[index];
    std::memcpy(input, fixture.input, sizeof(input));
    for (unsigned run = 0; run < warmups + runs; ++run) {
      ethos_benchmark_reset();
      const uint32_t start = osKernelGetSysTimerCount();
      auto output = module.forward(arguments);
      const uint32_t ticks = osKernelGetSysTimerCount() - start;
      const Sample sample{
          ticks, ethos_benchmark.cycles, ethos_benchmark.active_cycles,
          ethos_benchmark.invocations, ethos_benchmark.overflow};
      if (!output.ok() || output->size() != 1 || !output->front().isTensor()) {
        return -3;
      }
      const auto tensor = output->front().toTensor();
      if (tensor.scalar_type() != ScalarType::Char ||
          tensor.dim() != shape.size() ||
          !std::equal(shape.begin(), shape.end(), tensor.sizes().begin()) ||
          std::memcmp(tensor.const_data_ptr<int8_t>(), fixture.expected,
                      sizeof(input))) {
        return -4;
      }
      if (!sample.ticks || !sample.cycles || !sample.active ||
          sample.delegates != 1 || sample.overflow) {
        return -5;
      }
      if (run >= warmups) {
        result.samples[run - warmups] = sample;
      }
      if (run == warmups) {
        std::memcpy(result.output, tensor.const_data_ptr<int8_t>(),
                    sizeof(result.output));
      }
    }
  }
  return 0;
}

/** Print after timing completes so UART activity cannot affect measured
 * samples. */
void print_results() {
  for (size_t index = 0; index < benchmark::fixtures.size(); ++index) {
    const auto &result = results[index];
    std::printf("SDS_BENCH output=%s hex=", benchmark::fixtures[index].name);
    for (const auto code : result.output) {
      std::printf("%02x", static_cast<unsigned>(static_cast<uint8_t>(code)));
    }
    std::printf("\n");
    for (const auto &sample : result.samples) {
      std::printf("SDS_BENCH fixture=%s ticks=%" PRIu32 " cycles=%" PRIu64
                  " active=%" PRIu64 " delegates=%" PRIu32 " overflow=%" PRIu32
                  "\n",
                  benchmark::fixtures[index].name, sample.ticks, sample.cycles,
                  sample.active, sample.delegates, sample.overflow);
    }
  }
}

/** Load the precompiled method, query live clocks and run the three fixture
 * groups. */
int benchmark_forward() {
  uint32_t cpu_hz = 0, npu_hz = 0, service_error = 0;
  const auto timer_hz = osKernelGetSysTimerFreq();
  if (SERVICES_clocks_setting_get(se_services_s_handle,
                                  CLOCK_SETTING_EXTSYS0_FREQ, &cpu_hz,
                                  &service_error) != SERVICES_REQ_SUCCESS ||
      service_error || !cpu_hz ||
      SERVICES_clocks_setting_get(se_services_s_handle, CLOCK_SETTING_AXI_FREQ,
                                  &npu_hz,
                                  &service_error) != SERVICES_REQ_SUCCESS ||
      service_error || !npu_hz || !timer_hz) {
    return -1;
  }
  const auto crc = model_crc32();
  std::printf(
      "SDS_BENCH method=forward model_bytes=%lu model_addr=%p crc32=%08" PRIx32
      " timer_hz=%" PRIu32 " cpu_hz=%" PRIu32 " npu_hz=%" PRIu32 "\n",
      model_pte_size, static_cast<const void *>(model_pte), crc, timer_hz,
      cpu_hz, npu_hz);
  if (model_pte_size != MODEL_PTE_SIZE_BYTES || crc != MODEL_PTE_CRC32) {
    return -2;
  }
  auto *module = arm::embedded::initialize_runtime(
      model_pte, model_pte_size, method_pool, sizeof(method_pool), temp_pool,
      sizeof(temp_pool));
  if (!module || module->load_method("forward") != Error::Ok) {
    return -3;
  }
  const int status = run_benchmark(*module);
  if (status) {
    return status;
  }
  const auto memory = arm::embedded::runtime_memory_usage();
  std::printf("SDS_BENCH input_bytes=%zu weights_bytes=%" PRIu32
              " weights_addr=0x%08" PRIx32 " arena_bytes=%" PRIu32
              " arena_addr=0x%08" PRIx32
              " method_peak=%zu temp_peak=%zu pool_bytes_each=%u\n",
              sizeof(input), ethos_benchmark.weights_size,
              ethos_benchmark.weights_address, ethos_benchmark.arena_size,
              ethos_benchmark.arena_address, memory.method_peak,
              memory.temp_peak, pool_size);
  print_results();
  return 0;
}
} // namespace

/** Run once in the board's RTX application thread. */
extern "C" int app_main() {
  const int status = benchmark_forward();
  std::printf("SDS_BENCH result=%s status=%d warmups_per_fixture=%u "
              "samples_per_fixture=%u\n",
              status == 0 ? "PASS" : "FAIL", status, warmups, runs);
  std::fflush(stdout);
  return status;
}
