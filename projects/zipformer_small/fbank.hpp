// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dsp/transform_functions.h"

namespace zipformer {

class Fbank {
public:
    static constexpr unsigned sampleRate = 16000;
    static constexpr unsigned frameShift = 160;
    static constexpr unsigned bands = 80;
    static constexpr unsigned chunkFrames = 39;
    static constexpr unsigned chunkHop = 32;
    static constexpr unsigned chunkHopSamples = chunkHop * frameShift;

    bool initialize();
    void reset();

    // Consume PCM up to the first completed window. Release it before continuing.
    size_t accept(const int16_t *pcm, size_t count);
    bool ready() const { return frames_ == chunkFrames; }
    const float *features() const { return features_.data(); }
    void release();

private:
    static constexpr unsigned frameLength = 400;
    static constexpr unsigned fftLength = 512;
    static constexpr unsigned leadingReflection = (frameLength - frameShift) / 2;
    static constexpr unsigned overlap = chunkFrames - chunkHop;

    struct MelBin {
        int firstBand;
        float firstWeight;
        float secondWeight;
    };

    void computeFrame(float *output);
    void writeSamples(const int16_t *pcm, size_t count);

    arm_rfft_fast_instance_f32 fft_{};
    std::array<float, frameLength> window_{};
    std::array<MelBin, fftLength / 2> mel_{};
    std::array<int16_t, frameLength> pcm_{};
    std::array<float, fftLength> input_{};
    std::array<float, fftLength> spectrum_{};
    std::array<float, chunkFrames * bands> features_{};
    size_t write_ = 0;
    size_t samplesUntilFrame_ = frameLength - leadingReflection;
    unsigned frames_ = 0;
    bool firstFrame_ = true;
};

}  // namespace zipformer
