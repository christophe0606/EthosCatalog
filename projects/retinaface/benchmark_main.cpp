// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "RTE_Components.h"
#include CMSIS_device_header

#include "cmsis_os2.h"
#include "main.h"
#include "model_pte.h"
#include "retinaface_model.hpp"
#include "benchmark_fixture.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace {
constexpr unsigned runs = 5;
constexpr unsigned fixture_grid = 4;
constexpr unsigned tile_stride = RETINAFACE_EDGE / fixture_grid;
constexpr unsigned tile_count = sizeof(retinaface_fixture::tiles) / sizeof(retinaface_fixture::tiles[0]);
constexpr unsigned reference_boxes = sizeof(retinaface_fixture::boxes) / sizeof(retinaface_fixture::boxes[0]);
constexpr float minimum_iou = 0.80f;
static_assert(reference_boxes == fixture_grid * fixture_grid);

alignas(32) RetinaFaceInput input __attribute__((section(".bss.retinaface_app")));
alignas(32) uint16_t frame[RETINAFACE_PIXELS] __attribute__((section(".bss.retinaface_app")));
alignas(32) ScoredBox workspace[RETINAFACE_MAX_BOXES] __attribute__((section(".bss.retinaface_app")));
alignas(32) ScoredBox output[RETINAFACE_MAX_BOXES] __attribute__((section(".bss.retinaface_app")));

struct Sample {
    uint64_t cycles;
    uint64_t active_cycles;
    uint32_t ticks;
    uint32_t delegates;
    uint32_t overflow;
    uint32_t boxes;
    float min_iou;
};

void prepare_input(const RetinaFaceModel* model)
{
    std::fill_n(frame, RETINAFACE_PIXELS, retinaface_fixture::background);
    for (unsigned index = 0; index < reference_boxes; ++index) {
        const unsigned row = index / fixture_grid;
        const unsigned column = index % fixture_grid;
        const auto& tile = retinaface_fixture::tiles[index % tile_count];
        const unsigned inset = (tile_stride - tile.edge) / 2;
        const unsigned origin_y = row * tile_stride + inset;
        const unsigned origin_x = column * tile_stride + inset;
        const bool mirror = (row + column) % 2 != 0;
        for (unsigned y = 0; y < tile.edge; ++y) {
            for (unsigned x = 0; x < tile.edge; ++x) {
                const unsigned source_x = mirror ? tile.edge - 1 - x : x;
                frame[(origin_y + y) * RETINAFACE_EDGE + origin_x + x] = tile.pixels[y * tile.edge + source_x];
            }
        }
    }
    retinaface_prepare_input(model, frame, &input);
}

bool finite(const float* values, size_t elements)
{
    for (size_t i = 0; i < elements; ++i) {
        uint32_t bits;
        static_assert(sizeof(bits) == sizeof(values[i]));
        std::memcpy(&bits, values + i, sizeof(bits));
        // Test the IEEE 754 exponent even when fast math is enabled.
        if ((bits & 0x7f800000U) == 0x7f800000U) return false;
    }
    return true;
}

float overlap(const ScoredBox& a, const ScoredBox& b)
{
    const float width = std::max(0.0f, std::min(a.x1, b.x1) - std::max(a.x0, b.x0));
    const float height = std::max(0.0f, std::min(a.y1, b.y1) - std::max(a.y0, b.y0));
    const float intersection = width * height;
    const float union_area = (a.x1 - a.x0) * (a.y1 - a.y0) + (b.x1 - b.x0) * (b.y1 - b.y0) - intersection;
    return union_area > 0 ? intersection / union_area : 0;
}

float compare_boxes(unsigned count)
{
    if (count != reference_boxes) return 0;
    float lowest = 1;
    bool matched[reference_boxes]{};
    for (const auto& expected : retinaface_fixture::boxes) {
        float best_iou = 0;
        unsigned best_index = count;
        for (unsigned index = 0; index < count; ++index) {
            if (matched[index]) continue;
            const float iou = overlap(expected, output[index]);
            if (iou > best_iou) {
                best_iou = iou;
                best_index = index;
            }
        }
        if (best_index == count) return 0;
        matched[best_index] = true;
        lowest = std::min(lowest, best_iou);
    }
    return lowest;
}
}

extern "C" {
extern volatile uint32_t retinaface_model_crc32, retinaface_model_verified;
extern volatile uint32_t retinaface_ospi_hz, retinaface_axi_hz;
extern volatile uint32_t retinaface_method_peak, retinaface_temp_peak;
volatile int32_t retinaface_benchmark_status = -1;
volatile uint32_t retinaface_benchmark_timer_hz;
volatile uint32_t retinaface_benchmark_completed;
volatile uint32_t retinaface_benchmark_weights_address, retinaface_benchmark_weights_bytes;
volatile uint32_t retinaface_benchmark_arena_address, retinaface_benchmark_arena_bytes;
volatile Sample retinaface_benchmark_samples[runs];

__attribute__((noinline)) void retinaface_benchmark_done()
{
    __DMB();
}
}

namespace {
int benchmark()
{
    RetinaFaceModel* model = nullptr;
    const int load_status = retinaface_load(&model);
    if (load_status) return load_status;
    retinaface_benchmark_timer_hz = osKernelGetSysTimerFreq();
    prepare_input(model);

    for (unsigned iteration = 0; iteration <= runs; ++iteration) {
        RetinaFaceHead heads[RETINAFACE_HEAD_COUNT];
        uint32_t ticks;
        ethos_benchmark_reset();
        const int status = retinaface_forward(model, &input, heads, &ticks);
        if (status) return status;
        for (unsigned level = 0; level < RETINAFACE_HEAD_COUNT; ++level) {
            const size_t edge = 10U << level;
            const size_t cells = edge * edge;
            if (!finite(heads[level].logits, cells * 4) || !finite(heads[level].deltas, cells * 8)) return -601;
        }
        const uint32_t boxes = retinaface_decode(heads, workspace, output);
        const float iou = compare_boxes(boxes);
        const auto cycles = ethos_benchmark.cycles;
        const auto active = ethos_benchmark.active_cycles;
        const auto delegates = ethos_benchmark.invocations;
        const auto overflow = ethos_benchmark.overflow;
        retinaface_benchmark_weights_address = ethos_benchmark.weights_address;
        retinaface_benchmark_weights_bytes = ethos_benchmark.weights_size;
        retinaface_benchmark_arena_address = ethos_benchmark.arena_address;
        retinaface_benchmark_arena_bytes = ethos_benchmark.arena_size;
        if (iteration) {
            volatile Sample& sample = retinaface_benchmark_samples[iteration - 1];
            sample.cycles = cycles;
            sample.active_cycles = active;
            sample.ticks = ticks;
            sample.delegates = delegates;
            sample.overflow = overflow;
            sample.boxes = boxes;
            sample.min_iou = iou;
            ++retinaface_benchmark_completed;
        }
        if (delegates != 1 || !cycles || cycles != active || overflow) return -602;
        if (iou < minimum_iou) return -603;
    }
    return 0;
}

void print_benchmark()
{
    // Emit results after the final timed forward so UART cannot affect a sample.
    std::printf("RETINAFACE_BENCH status=%" PRId32 " completed=%" PRIu32
                " model_verified=%" PRIu32 " model_crc32=%" PRIu32
                " timer_hz=%" PRIu32 " cpu_hz=%" PRIu32 " npu_hz=%" PRIu32
                " ospi_hz=%" PRIu32 "\n",
                retinaface_benchmark_status, retinaface_benchmark_completed,
                retinaface_model_verified, retinaface_model_crc32, retinaface_benchmark_timer_hz,
                SystemCoreClock, retinaface_axi_hz, retinaface_ospi_hz);
    std::printf("RETINAFACE_MEMORY weights_address=%" PRIu32 " weights_bytes=%" PRIu32
                " arena_address=%" PRIu32 " arena_bytes=%" PRIu32
                " method_peak_bytes=%" PRIu32 " temp_peak_bytes=%" PRIu32 "\n",
                retinaface_benchmark_weights_address, retinaface_benchmark_weights_bytes,
                retinaface_benchmark_arena_address, retinaface_benchmark_arena_bytes,
                retinaface_method_peak, retinaface_temp_peak);
    for (unsigned i = 0; i < retinaface_benchmark_completed; ++i) {
        const auto& sample = retinaface_benchmark_samples[i];
        std::printf("RETINAFACE_SAMPLE cycles=%" PRIu64 " active_cycles=%" PRIu64
                    " ticks=%" PRIu32 " delegates=%" PRIu32 " overflow=%" PRIu32
                    " boxes=%" PRIu32 " min_iou=%.9g\n",
                    sample.cycles, sample.active_cycles, sample.ticks, sample.delegates,
                    sample.overflow, sample.boxes, static_cast<double>(sample.min_iou));
    }
    std::fflush(stdout);
}
}

extern "C" int app_main(void)
{
    const int result = benchmark();
    retinaface_benchmark_status = result;
    print_benchmark();
    retinaface_benchmark_done();
    return result;
}
