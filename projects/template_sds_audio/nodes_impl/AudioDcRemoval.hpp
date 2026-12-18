// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AudioFrameEvent.hpp"
#include "IdentifiedNode.hpp"

/** @brief Center the recorded PCM around zero with saturating subtraction. */
template <typename In, int inputSamples, typename Out, int outputSamples>
class AudioDcRemoval final
    : public GenericNode<In, inputSamples, Out, outputSamples>,
      public ContextSwitch,
      public ResettableStreamState {
  static_assert(std::is_same_v<In, int16_t> && std::is_same_v<Out, int16_t>);
  static_assert(inputSamples == sds_audio::frameSamples &&
                outputSamples == sds_audio::frameSamples);

public:
  AudioDcRemoval(FIFOBase<In> &input, FIFOBase<Out> &output,
                 const AudioDcRemovalParams &params)
      : GenericNode<In, inputSamples, Out, outputSamples>(input, output),
        offset_(params.offset) {}

  int run() final {
    const auto *input = this->getReadBuffer(0);
    auto *output = this->getWriteBuffer(0);
    for (int i = 0; i < inputSamples; ++i) {
      const int32_t centered = int32_t{input[i]} - offset_;
      output[i] = static_cast<int16_t>(
          std::clamp<int32_t>(centered, INT16_MIN, INT16_MAX));
    }
    this->getReadBuffer();
    this->getWriteBuffer();
    return CG_SUCCESS;
  }

  // The fixed-offset operation has no history across firings.
  void resetState() final {}
  int pause() final { return CG_SUCCESS; }
  int resume() final { return CG_SUCCESS; }

private:
  const int16_t offset_;
};
