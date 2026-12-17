// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "RTE_Components.h"
#include CMSIS_device_header

#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "main.h"
#include "model_pte.h"
#include "ocria_image.hpp"

#include "ocria_benchmark_fixture.hpp"
#include "ocria_latin_charset.hpp"

#if OCRIA_MODEL_MRAM
#include "app_mem_regions.h"
#include "mram_model_region.h"
#endif

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {
using executorch::aten::ScalarType;
using executorch::aten::Tensor;
using executorch::aten::TensorImpl;

constexpr unsigned runs = 9;
constexpr unsigned lines = std::size(ocria_fixture::crops);
static_assert(lines == std::size(ocria_fixture::text));
static_assert(std::size(ocria_fixture::mask) * 8 == ocria::mask_pixels);
static_assert(std::size(ocria::model_data::latin_charset) ==
              ocria::token_classes - 1);

// Writable NPU buffers use SRAM0. The temporary pool is shared by both calls.
alignas(32) std::uint8_t method_pool[128 * 1024]
    __attribute__((section(APP_POOL_SECTION)));
alignas(32) std::uint8_t temp_pool[2 * 1024 * 1024]
    __attribute__((section(APP_POOL_SECTION)));
// Execution is sequential and each method is unloaded before the next load.
alignas(32) std::uint8_t planned_arena[393120]
    __attribute__((section(APP_POOL_SECTION)));

// Sharing the planned arena leaves room for the fixture buffers in SRAM0.
alignas(32) float input[3 * ocria::image_pixels]
    __attribute__((section(APP_POOL_SECTION)));
std::uint16_t frame[ocria::image_pixels]
    __attribute__((section(APP_POOL_SECTION)));
ocria::BoxWorkspace workspace __attribute__((section(APP_POOL_SECTION)));

using Shape = std::array<TensorImpl::SizesType, 4>;
using Order = std::array<TensorImpl::DimOrderType, 4>;
constexpr Shape detect_input{1, 3, ocria::image_edge, ocria::image_edge};
constexpr Shape recognize_input{1, 1, ocria::line_height, ocria::line_width};
constexpr Shape detect_output{1, 1, ocria::mask_edge, ocria::mask_edge};
constexpr std::array<TensorImpl::SizesType, 3> recognize_output{
    1, ocria::token_classes, ocria::token_steps};
constexpr Order detector_order{2, 0, 3, 1};
constexpr Order identity{0, 1, 2, 3};

struct Sample {
  std::uint64_t cycles, active;
  std::uint32_t ticks, invocations, overflow;
  std::uint32_t weights_address, weights_bytes, arena_address, arena_bytes;
  std::uint32_t fixture, matches;
  float mask_iou, box_iou;
  char text[64];
};

struct Measurement {
  std::int32_t status;
  std::uint32_t completed, planned, method_delta, method_peak, temp_peak;
  Sample samples[runs];
};

/** Verify every byte in the selected storage before handing it to ExecuTorch.
 */
std::uint32_t crc32(const unsigned char *data, std::size_t size) {
  std::uint32_t crc = 0xffffffffU;
  for (std::size_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}

/** Use an IEEE 754 bit test so -ffast-math cannot remove the check. */
bool finite(const float *values, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    std::uint32_t bits;
    std::memcpy(&bits, values + i, sizeof(bits));
    if ((bits & 0x7f800000U) == 0x7f800000U)
      return false;
  }
  return true;
}

unsigned area(const ocria::TextBox &box) {
  return (box.right - box.left) * (box.bottom - box.top);
}

float overlap(const ocria::TextBox &a, const ocria::TextBox &b) {
  const int width =
      std::max(0, std::min(a.right, b.right) - std::max(a.left, b.left));
  const int height =
      std::max(0, std::min(a.bottom, b.bottom) - std::max(a.top, b.top));
  const unsigned intersection = width * height;
  return static_cast<float>(intersection) / (area(a) + area(b) - intersection);
}

/** Compare the thresholded output and decoded text boxes to direct ONNX. */
bool check_detector(const float *probabilities, Sample &sample) {
  if (!finite(probabilities, ocria::mask_pixels))
    return false;
  unsigned intersection = 0, union_pixels = 0;
  for (unsigned i = 0; i < ocria::mask_pixels; ++i) {
    const bool expected = (ocria_fixture::mask[i / 8] >> (i % 8)) & 1U;
    const bool actual = probabilities[i] >= ocria::text_threshold;
    intersection += expected && actual;
    union_pixels += expected || actual;
  }
  sample.mask_iou = static_cast<float>(intersection) / union_pixels;
  ocria::TextBox boxes[lines + 1];
  sample.matches =
      ocria::text_boxes(probabilities, workspace, boxes, std::size(boxes));
  if (sample.matches != lines)
    return false;
  sample.box_iou = 1.0f;
  for (unsigned i = 0; i < lines; ++i)
    sample.box_iou =
        std::min(sample.box_iou, overlap(boxes[i], ocria_fixture::crops[i]));
  return sample.mask_iou >= 0.70f && sample.box_iou >= 0.65f;
}

/** Use fixed ONNX crops so detector differences cannot affect recognition. */
bool check_recognizer(const float *scores, Sample &sample) {
  if (!finite(scores, ocria::token_classes * ocria::token_steps))
    return false;
  ocria::decode_line(scores, ocria::model_data::latin_charset, sample.text,
                     sizeof(sample.text));
  sample.matches =
      std::strcmp(sample.text, ocria_fixture::text[sample.fixture]) == 0;
  return sample.matches;
}

/** Measure the invocation only. Collect correctness and PMU after it returns.
 */
int measure(arm::embedded::EmbeddedModule &module, bool detector,
            Measurement &measurement) {
  const std::string method = detector ? "detect" : "recognize";
  auto shape = detector ? detect_input : recognize_input;
  auto order = detector ? detector_order : identity;
  std::array<TensorImpl::StridesType, 4> strides{};
  TensorImpl::StridesType stride = 1;
  for (auto axis = order.rbegin(); axis != order.rend(); ++axis) {
    strides[*axis] = stride;
    stride *= shape[*axis];
  }
  const auto meta = module.method_meta(method);
  if (!meta.ok() || meta->num_inputs() != 1 || meta->num_outputs() != 1 ||
      meta->num_memory_planned_buffers() != 1)
    return -401;
  const auto input_meta = meta->input_tensor_meta(0);
  if (!input_meta.ok() || input_meta->scalar_type() != ScalarType::Float ||
      input_meta->sizes().size() != shape.size() ||
      input_meta->dim_order().size() != order.size() ||
      !std::equal(shape.begin(), shape.end(), input_meta->sizes().begin()) ||
      !std::equal(order.begin(), order.end(), input_meta->dim_order().begin()))
    return -402;

  const auto planned = meta->memory_planned_buffer_size(0);
  if (!planned.ok() ||
      static_cast<std::size_t>(planned.get()) > sizeof(planned_arena))
    return -403;
  measurement.planned = planned.get();
  Span<std::uint8_t> span(planned_arena, sizeof(planned_arena));
  HierarchicalAllocator arena(Span<Span<std::uint8_t>>(&span, 1));
  const auto before = arm::embedded::runtime_memory_usage().method_peak;
  const auto loaded = module.load_method(method, &arena);
  if (loaded != Error::Ok)
    return -static_cast<int>(loaded);

  TensorImpl tensor(ScalarType::Float, shape.size(), shape.data(), input,
                    order.data(), strides.data());
  const std::vector<EValue> args{EValue(Tensor(&tensor))};
  if (detector)
    ocria::detector_input(frame, input, ocria::DetectorLayout::interleaved);

  int status = 0;
  // One warm-up per fixture. Nine measured calls give each crop equal weight.
  const unsigned warmups = detector ? 1 : lines;
  for (unsigned i = 0; i < runs + warmups; ++i) {
    Sample sample{};
    sample.fixture = detector ? 0 : i % lines;
    if (!detector && !ocria::recognizer_input(
                         frame, ocria_fixture::crops[sample.fixture], input)) {
      status = -404;
      break;
    }
    ethos_benchmark_reset();
    const auto start = osKernelGetSysTimerCount();
    const auto result = module.execute(method, args);
    sample.ticks = osKernelGetSysTimerCount() - start;
    if (!result.ok()) {
      status = -static_cast<int>(result.error());
      break;
    }
    sample.cycles = ethos_benchmark.cycles;
    sample.active = ethos_benchmark.active_cycles;
    sample.invocations = ethos_benchmark.invocations;
    sample.overflow = ethos_benchmark.overflow;
    sample.weights_address = ethos_benchmark.weights_address;
    sample.weights_bytes = ethos_benchmark.weights_size;
    sample.arena_address = ethos_benchmark.arena_address;
    sample.arena_bytes = ethos_benchmark.arena_size;
    if (result->size() != 1 || !result->front().isTensor()) {
      status = -405;
      break;
    }
    const auto output = result->front().toTensor();
    const auto sizes = output.sizes();
    const auto dimensions =
        detector ? detect_output.size() : recognize_output.size();
    const auto *expected =
        detector ? detect_output.data() : recognize_output.data();
    if (output.scalar_type() != ScalarType::Float ||
        sizes.size() != dimensions ||
        !std::equal(expected, expected + dimensions, sizes.begin()) ||
        output.dim_order().size() != dimensions ||
        !std::equal(identity.begin(), identity.begin() + dimensions,
                    output.dim_order().begin())) {
      status = -406;
      break;
    }
    const auto *data = output.const_data_ptr<float>();
    const bool correct = detector ? check_detector(data, sample)
                                  : check_recognizer(data, sample);
    if (i >= warmups)
      measurement.samples[measurement.completed++] = sample;
#if OCRIA_MODEL_MRAM
    // Exact relocations of the two OSPI delegate payloads for this PTE.
    const auto weight_base =
        OCRIA_MRAM_MODEL_BASE + (detector ? 0x1d6a50U : 0x5950U);
    const auto weight_size = detector ? 244016U : 1885840U;
    const bool weights_valid = sample.weights_address == weight_base &&
                               sample.weights_bytes == weight_size;
#else
    const bool weights_valid = sample.weights_address >= 0xC0000000U &&
                               sample.weights_address < 0xC2000000U;
#endif
    if (sample.invocations != 1 || !sample.cycles ||
        sample.cycles != sample.active || sample.overflow || !weights_valid ||
        sample.arena_address < 0x02000000U ||
        sample.arena_address >= 0x02400000U)
      status = -407;
    else if (!correct && status == 0)
      status = -408;
  }
  const auto usage = arm::embedded::runtime_memory_usage();
  measurement.method_peak = usage.method_peak;
  measurement.method_delta = usage.method_peak - before;
  measurement.temp_peak = usage.temp_peak;
  module.unload_method(method);
  return status;
}
} // namespace

extern "C" {
extern std::uint32_t GetSystemAXIClock(void);
volatile std::int32_t ocria_bench_status = -1;
volatile std::uint32_t ocria_bench_crc, ocria_bench_timer_hz,
    ocria_bench_npu_hz;
Measurement ocria_bench_detect{}, ocria_bench_recognize{};

/** Debugger anchor for reading results independently of the UART connection. */
__attribute__((noinline)) void ocria_bench_done() { __DMB(); }
}

namespace {
int benchmark() {
#if OCRIA_MODEL_MRAM
  static_assert(MODEL_PTE_CRC32 == 0xcc7dc7a3U);
  static_assert(MODEL_PTE_SIZE_BYTES <=
                OCRIA_MRAM_MODEL_LIMIT - OCRIA_MRAM_MODEL_BASE);
  if (reinterpret_cast<std::uintptr_t>(model_pte) != OCRIA_MRAM_MODEL_BASE)
    return -312;
#endif
  ocria_bench_crc = crc32(model_pte, model_pte_size);
  if (model_pte_size != MODEL_PTE_SIZE_BYTES ||
      ocria_bench_crc != MODEL_PTE_CRC32)
    return -311;
  auto *next = frame;
  for (const auto &run : ocria_fixture::pixels) {
    std::fill_n(next, run.count, run.pixel);
    next += run.count;
  }
  auto *module = arm::embedded::initialize_runtime(
      model_pte, model_pte_size, method_pool, sizeof(method_pool), temp_pool,
      sizeof(temp_pool));
  if (!module)
    return -400;
  ocria_bench_timer_hz = osKernelGetSysTimerFreq();
  ocria_bench_npu_hz = GetSystemAXIClock();
  // Recognition needs less scratch. Running it first captures its own temp
  // high-water mark before detection increases the allocator lifetime peak.
  ocria_bench_recognize.status = measure(*module, false, ocria_bench_recognize);
  ocria_bench_detect.status = measure(*module, true, ocria_bench_detect);
  return ocria_bench_detect.status ? ocria_bench_detect.status
                                   : ocria_bench_recognize.status;
}

/** Report after both loops so serial traffic stays outside timed intervals. */
void report(const char *method, const Measurement &data) {
  std::printf("OCRIA_METHOD %s status=%" PRId32 " completed=%" PRIu32
              " planned=%" PRIu32 " method_delta=%" PRIu32
              " method_peak=%" PRIu32 " temp_peak=%" PRIu32 "\n",
              method, data.status, data.completed, data.planned,
              data.method_delta, data.method_peak, data.temp_peak);
  for (unsigned i = 0; i < data.completed; ++i) {
    const auto &sample = data.samples[i];
    std::printf(
        "OCRIA_SAMPLE %s fixture=%" PRIu32 " ticks=%" PRIu32 " cycles=%" PRIu64
        " active=%" PRIu64 " calls=%" PRIu32 " overflow=%" PRIu32
        " weights=0x%08" PRIx32 " weights_bytes=%" PRIu32 " arena=0x%08" PRIx32
        " arena_bytes=%" PRIu32 " matches=%" PRIu32
        " mask_iou=%.6f box_iou=%.6f text=\"%s\"\n",
        method, sample.fixture, sample.ticks, sample.cycles, sample.active,
        sample.invocations, sample.overflow, sample.weights_address,
        sample.weights_bytes, sample.arena_address, sample.arena_bytes,
        sample.matches, static_cast<double>(sample.mask_iou),
        static_cast<double>(sample.box_iou), sample.text);
  }
}
} // namespace

extern "C" int app_main() {
  ocria_bench_status = benchmark();
  std::printf("OCRIA_BENCH status=%" PRId32 " crc32=%08" PRIx32
              " expected_crc32=%08" PRIx32 " timer_hz=%" PRIu32
              " npu_hz=%" PRIu32 "\n",
              ocria_bench_status, ocria_bench_crc, MODEL_PTE_CRC32,
              ocria_bench_timer_hz, ocria_bench_npu_hz);
  report("detect", ocria_bench_detect);
  report("recognize", ocria_bench_recognize);
  std::fflush(stdout);
  ocria_bench_done();
  return ocria_bench_status;
}
