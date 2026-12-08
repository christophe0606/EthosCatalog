// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "fbank.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(__ARM_FEATURE_MVE) && (__ARM_FEATURE_MVE & 2)
#include <arm_mve.h>
#endif

namespace zipformer {
namespace {

constexpr float pcmScale = 1.0f / 32768.0f;

int32_t normalizePcm(const int16_t *samples, float *normalized, size_t count) {
    int32_t sum = 0;
    size_t i = 0;
#if defined(__ARM_FEATURE_MVE) && (__ARM_FEATURE_MVE & 2)
    for (; i + 4 <= count; i += 4) {
        const int32x4_t values = vldrhq_s32(samples + i);
        sum = vaddvaq_s32(sum, values);
        vstrwq_f32(normalized + i, vmulq_n_f32(vcvtq_f32_s32(values), pcmScale));
    }
#endif
    for (; i < count; ++i) {
        const int32_t value = samples[i];
        sum += value;
        normalized[i] = static_cast<float>(value) * pcmScale;
    }
    return sum;
}

float melFrequency(float frequency) {
    return 1127.0f * std::log(1.0f + frequency / 700.0f);
}

}  // namespace

bool Fbank::initialize() {
    if (arm_rfft_fast_init_512_f32(&fft_) != ARM_MATH_SUCCESS) return false;

    constexpr double twoPi = 6.2831853071795864769;
    for (unsigned i = 0; i < frameLength; ++i) {
        const double phase = twoPi * i / (frameLength - 1);
        window_[i] = static_cast<float>(std::pow(0.5 - 0.5 * std::cos(phase), 0.85));
    }
    const float low = melFrequency(20.0f);
    const float high = melFrequency(sampleRate / 2.0f - 400.0f);
    const float step = (high - low) / (bands + 1);
    for (unsigned i = 0; i < mel_.size(); ++i) {
        const float mel = melFrequency(i * (static_cast<float>(sampleRate) / fftLength));
        if (mel <= low || mel >= high) {
            mel_[i] = {-2, 0.0f, 0.0f};
            continue;
        }
        const float position = (mel - low) / step;
        const int center = static_cast<int>(position);
        const float fraction = position - center;
        mel_[i] = {center - 1, 1.0f - fraction, fraction};
    }
    reset();
    return true;
}

void Fbank::reset() {
    write_ = 0;
    samplesUntilFrame_ = frameLength - leadingReflection;
    frames_ = 0;
    firstFrame_ = true;
}

void Fbank::writeSamples(const int16_t *pcm, size_t count) {
    const size_t contiguous = std::min(count, pcm_.size() - write_);
    std::copy_n(pcm, contiguous, pcm_.data() + write_);
    std::copy_n(pcm + contiguous, count - contiguous, pcm_.data());
    write_ = (write_ + count) % frameLength;
}

size_t Fbank::accept(const int16_t *pcm, size_t count) {
    size_t consumed = 0;
    while (consumed < count && !ready()) {
        const size_t take = std::min(count - consumed, samplesUntilFrame_);
        writeSamples(pcm + consumed, take);
        consumed += take;
        samplesUntilFrame_ -= take;
        if (samplesUntilFrame_ == 0) {
            computeFrame(features_.data() + frames_ * bands);
            firstFrame_ = false;
            ++frames_;
            samplesUntilFrame_ = frameShift;
        }
    }
    return consumed;
}

void Fbank::release() {
    if (!ready()) return;
    std::memmove(features_.data(), features_.data() + chunkHop * bands,
                 overlap * bands * sizeof(float));
    frames_ = overlap;
}

void Fbank::computeFrame(float *output) {
    // Every normalized PCM16 sample is exact. A full frame has at most 400
    // terms, so even the worst signed sum fits exactly in a float mantissa.
    static_assert(frameLength * 32768U <= (1U << std::numeric_limits<float>::digits));
    int32_t pcmSum = 0;
    if (firstFrame_) {
        for (unsigned i = 0; i < leadingReflection; ++i) {
            const int32_t value = pcm_[leadingReflection - 1 - i];
            pcmSum += value;
            input_[i] = static_cast<float>(value) * pcmScale;
        }
        pcmSum += normalizePcm(pcm_.data(), input_.data() + leadingReflection, frameLength - leadingReflection);
    } else {
        const size_t contiguous = frameLength - write_;
        pcmSum = normalizePcm(pcm_.data() + write_, input_.data(), contiguous);
        pcmSum += normalizePcm(pcm_.data(), input_.data() + contiguous, write_);
    }

    const float mean = (static_cast<float>(pcmSum) * pcmScale) / frameLength;
    constexpr float preemphasis = 0.97f;
    unsigned i = frameLength - 1;
#if defined(__ARM_FEATURE_MVE) && (__ARM_FEATURE_MVE & 2)
    // Process high indices first. Each lane uses the original preceding
    // sample, so the overlapping loads must precede the in-place store.
    for (; i >= 4; i -= 4) {
        const unsigned base = i - 3;
        const float32x4_t current = vsubq_n_f32(vldrwq_f32(input_.data() + base), mean);
        const float32x4_t previous = vsubq_n_f32(vldrwq_f32(input_.data() + base - 1), mean);
        const float32x4_t emphasized = vsubq_f32(current, vmulq_n_f32(previous, preemphasis));
        vstrwq_f32(input_.data() + base, vmulq_f32(emphasized, vldrwq_f32(window_.data() + base)));
    }
    for (unsigned sample = 0; sample <= i; ++sample) input_[sample] -= mean;
#else
    for (unsigned sample = 0; sample < frameLength; ++sample) input_[sample] -= mean;
#endif
    for (; i != 0; --i) {
        input_[i] = (input_[i] - preemphasis * input_[i - 1]) * window_[i];
    }
    input_[0] *= (1.0f - preemphasis) * window_[0];
    std::fill(input_.begin() + frameLength, input_.end(), 0.0f);

    arm_rfft_fast_f32(&fft_, input_.data(), spectrum_.data(), 0);
    std::fill_n(output, bands, 0.0f);
    // The DC and Nyquist bins are outside the configured mel passband.
    for (unsigned i = 1; i < mel_.size(); ++i) {
        const auto &bin = mel_[i];
        if (bin.firstBand < -1) continue;
        const float re = spectrum_[2 * i];
        const float im = spectrum_[2 * i + 1];
        const float power = re * re + im * im;
        if (bin.firstBand >= 0) output[bin.firstBand] += bin.firstWeight * power;
        const unsigned next = static_cast<unsigned>(bin.firstBand + 1);
        if (next < bands) output[next] += bin.secondWeight * power;
    }
    for (unsigned i = 0; i < bands; ++i) {
        output[i] = std::log(std::max(output[i], std::numeric_limits<float>::epsilon()));
    }
}

}  // namespace zipformer
