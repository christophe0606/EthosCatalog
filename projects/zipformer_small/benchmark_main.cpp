// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "RTE_Components.h"
#include CMSIS_device_header
#include "cmsis_os2.h"
#include "embedded_runtime.hpp"
#include "main.h"
#include "model/model_test_data.hpp"
#include "network.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

namespace {
constexpr unsigned runs = 5;
constexpr unsigned embeddingCount = zipformer::encoderFrames * zipformer::encoderWidth;
using namespace zipformer;

static_assert(std::size(test_data::encoderFeatures) == test_data::replayChunkCount * encoderFeatureCount);
static_assert(std::size(test_data::encoderEmbeddings) == 2 * embeddingCount);
static_assert(std::size(test_data::predictorContext) == predictorContext);
static_assert(std::size(test_data::predictorEmbedding) == predictorWidth);
static_assert(std::size(test_data::joinerEncoder) == encoderWidth);
static_assert(std::size(test_data::joinerPredictor) == predictorWidth);
static_assert(std::size(test_data::joinerLogits) == vocabulary);

struct Sample {
    uint32_t ticks;
    uint32_t kernelTicks;
    uint32_t methodTicks;
    uint32_t methodKernelTicks;
    uint32_t delegates;
    uint32_t overflow;
    uint32_t weightsPeak;
    uint32_t arenaPeak;
    uint64_t npuCycles;
    uint64_t activeCycles;
    float maxAbsoluteError;
    float rmse;
};

struct Timer {
    uint32_t kernelStart;
    uint32_t sysStart;
};

volatile uint32_t weightsPeak;
volatile uint32_t arenaPeak;

Timer begin() {
    ethos_benchmark_reset();
    weightsPeak = 0;
    arenaPeak = 0;
    return {osKernelGetTickCount(), osKernelGetSysTimerCount()};
}

void recordTiming(const Timer &timer, volatile Sample &sample, const MethodTiming &method = {}) {
    sample.ticks = osKernelGetSysTimerCount() - timer.sysStart;
    sample.kernelTicks = osKernelGetTickCount() - timer.kernelStart;
    sample.methodTicks = method.ticks;
    sample.methodKernelTicks = method.kernelTicks;
    sample.delegates = ethos_benchmark.invocations;
    sample.overflow = ethos_benchmark.overflow;
    sample.weightsPeak = weightsPeak;
    sample.arenaPeak = arenaPeak;
    sample.npuCycles = ethos_benchmark.cycles;
    sample.activeCycles = ethos_benchmark.active_cycles;
}

bool recordDifference(const float *output, const float *reference, size_t count, volatile Sample &sample) {
    float sum = 0.0f;
    float peak = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        // Check the IEEE-754 exponent because the Release build uses fast-math.
        uint32_t bits;
        std::memcpy(&bits, &output[i], sizeof(bits));
        if ((bits & 0x7f800000U) == 0x7f800000U) return false;
        const float difference = output[i] - reference[i];
        peak = std::max(peak, std::fabs(difference));
        sum += difference * difference;
    }
    sample.maxAbsoluteError = peak;
    sample.rmse = std::sqrt(sum / static_cast<float>(count));
    return sample.delegates > 0 && sample.overflow == 0;
}

alignas(32) float frames[embeddingCount];
alignas(32) float prediction[predictorWidth];
alignas(32) float logits[vocabulary];
}  // namespace

extern "C" {
volatile Sample zipformer_samples[3][runs];
volatile Sample zipformer_encoder_initial[runs];
volatile Sample zipformer_replay;
volatile uint32_t zipformer_bench_timer_hz;
volatile uint32_t zipformer_bench_kernel_hz;
volatile uint32_t zipformer_method_peak;
volatile uint32_t zipformer_temp_peak;
volatile uint32_t zipformer_bench_stage;
volatile uint32_t zipformer_expected_token;
volatile uint32_t zipformer_actual_token;
volatile uint32_t zipformer_replay_tokens;
volatile int32_t zipformer_replay_ids[test_data::replayChunkCount * encoderFrames];
volatile int32_t zipformer_bench_status;

void ethosu_delegate_profile(unsigned, uint32_t, uint32_t weightsSize, uint64_t) {
    if (weightsSize > weightsPeak) weightsPeak = weightsSize;
    const uint32_t arenaSize = ethos_benchmark.arena_size;
    if (arenaSize > arenaPeak) arenaPeak = arenaSize;
}

__attribute__((noinline)) void zipformer_benchmark_done() {
    __DMB();
}
}

namespace {

unsigned token(const float *scores) {
    return static_cast<unsigned>(std::max_element(scores, scores + vocabulary) - scores);
}

int benchmarkEncoder() {
    // Each measured pair starts from the defined initial state and feeds the
    // returned cache into the consecutive second chunk. Repeat after one warmup.
    for (unsigned i = 0; i <= runs; ++i) {
        resetEncoder();
        for (unsigned chunk = 0; chunk < 2; ++chunk) {
            MethodTiming method{};
            const Timer timer = begin();
            const int status = encode(test_data::encoderFeatures + chunk * encoderFeatureCount, frames, &method);
            if (status) return status;
            if (i == 0) continue;
            auto &sample = chunk == 0 ? zipformer_encoder_initial[i - 1] : zipformer_samples[0][i - 1];
            recordTiming(timer, sample, method);
            if (!recordDifference(frames, test_data::encoderEmbeddings + chunk * embeddingCount,
                                  embeddingCount, sample)) return -30;
        }
    }
    return 0;
}

int benchmarkPredictor() {
    for (unsigned i = 0; i <= runs; ++i) {
        MethodTiming method{};
        const Timer timer = begin();
        const int status = predict(test_data::predictorContext, prediction, &method);
        if (status) return status;
        if (i == 0) continue;
        auto &sample = zipformer_samples[1][i - 1];
        recordTiming(timer, sample, method);
        if (!recordDifference(prediction, test_data::predictorEmbedding, predictorWidth, sample)) return -31;
    }
    return 0;
}

int benchmarkJoiner() {
    for (unsigned i = 0; i <= runs; ++i) {
        MethodTiming method{};
        const Timer timer = begin();
        const int status = join(test_data::joinerEncoder, test_data::joinerPredictor, logits, &method);
        if (status) return status;
        if (i == 0) continue;
        auto &sample = zipformer_samples[2][i - 1];
        recordTiming(timer, sample, method);
        if (!recordDifference(logits, test_data::joinerLogits, vocabulary, sample)) return -32;
        zipformer_expected_token = token(test_data::joinerLogits);
        zipformer_actual_token = token(logits);
    }
    return 0;
}

int replay() {
    int32_t context[predictorContext] = {};
    std::array<int32_t, test_data::replayChunkCount * encoderFrames> emitted{};
    unsigned count = 0;
    resetEncoder();
    const Timer timer = begin();
    int status = predict(context, prediction);
    for (unsigned chunk = 0; status == 0 && chunk < test_data::replayChunkCount; ++chunk) {
        status = encode(test_data::encoderFeatures + chunk * encoderFeatureCount, frames);
        for (unsigned frame = 0; status == 0 && frame < encoderFrames; ++frame) {
            status = join(frames + frame * encoderWidth, prediction, logits);
            if (status) return status;
            const unsigned next = token(logits);
            if (next == 0) continue;
            context[0] = context[1];
            context[1] = static_cast<int32_t>(next);
            emitted[count++] = context[1];
            status = predict(context, prediction);
        }
    }
    recordTiming(timer, zipformer_replay);
    zipformer_replay_tokens = count;
    for (unsigned i = 0; i < count; ++i) zipformer_replay_ids[i] = emitted[i];
    if (status) return status;
    return count == std::size(test_data::replayTokens) &&
        std::equal(emitted.begin(), emitted.begin() + count, test_data::replayTokens) ? 0 : -33;
}

int benchmark() {
    zipformer_bench_stage = 1;
    zipformer_bench_timer_hz = osKernelGetSysTimerFreq();
    zipformer_bench_kernel_hz = osKernelGetTickFreq();
    int status = initializeNetwork();
    if (status) return status;
    // Run the small methods first so their timings are available if the encoder
    // requires further work. Each call records its own PMU interval.
    zipformer_bench_stage = 2;
    status = benchmarkPredictor();
    if (status) return status;
    zipformer_bench_stage = 3;
    status = benchmarkJoiner();
    if (status) return status;
    zipformer_bench_stage = 4;
    status = benchmarkEncoder();
    if (status) return status;
    zipformer_bench_stage = 5;
    status = replay();
    if (!status) zipformer_bench_stage = 6;
    return status;
}

}  // namespace

extern "C" int app_main() {
    const int status = benchmark();
    const auto usage = arm::embedded::runtime_memory_usage();
    zipformer_method_peak = usage.method_peak;
    zipformer_temp_peak = usage.temp_peak;
    zipformer_bench_status = status;
    app_result = status;
    zipformer_benchmark_done();
    return status;
}
