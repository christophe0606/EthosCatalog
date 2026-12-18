// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Load forward and verify the fixed int8 tensor ABI. */
bool sds_audio_inversion_init(void *module);

/** @brief Run forward on 80 centered samples and write 160 bytes of Q14 PCM. */
bool sds_audio_inversion_forward(void *module, const int16_t *pcm,
                                 void *output);

#ifdef __cplusplus
}
#endif

#if defined(__cplusplus) && !defined(SDS_AUDIO_INVERSION_BACKEND_ONLY)
#include "AudioFrameEvent.hpp"
#include "BufferEvent.hpp"

/** @brief Run one Ethos inversion per recorded frame on the event worker. */
class EthosInversion final : public StreamNode {
public:
  EthosInversion(EventQueue *queue, const EthosInversionParams &params)
      : module_(params.hw_ ? params.hw_->model : nullptr),
        pool_(params.payloadPool), output_(queue) {}

  cg_status init() final {
    return module_ && pool_ && sds_audio_inversion_init(module_)
               ? CG_SUCCESS
               : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      output_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    return sds_audio::receiveFrame(port, std::move(event),
                                   [&](uint32_t timeslot, BufferPtr input) {
                                     return forward(timeslot, std::move(input));
                                   });
  }

private:
  cg_status forward(uint32_t timeslot, BufferPtr input) {
    int16_t pcm[sds_audio::frameSamples];
    const auto read =
        stream_buffer::read(input, [&](const std::byte *data, uint32_t size) {
          if (size != sizeof(pcm))
            return CG_BUFFER_ERROR;
          std::memcpy(pcm, data, size);
          return CG_SUCCESS;
        });
    if (read != CG_SUCCESS)
      return read;

    // Keep the input lease live through inference so the Q14 output uses a
    // distinct pool block even though both payloads are 160 bytes.
    auto result = stream_buffer::allocate(pool_, sds_audio::frameBytes);
    if (!result)
      return CG_MEMORY_ALLOCATION_FAILURE;
    const auto write =
        buffer::writeBuffer(result, [&](std::byte *data, uint32_t size) {
          return size == sizeof(pcm) &&
                         sds_audio_inversion_forward(module_, pcm, data)
                     ? CG_SUCCESS
                     : CG_BUFFER_ERROR;
        });
    if (write != CG_SUCCESS)
      return write;
    input = BufferPtr{};
    return output_.post(kValue, timeslot, std::move(result));
  }

  void *const module_;
  const osMemoryPoolId_t pool_;
  buffer::Output output_;
};
#endif
