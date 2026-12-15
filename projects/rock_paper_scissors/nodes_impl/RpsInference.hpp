// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BufferEvent.hpp"
#include "app_params.h"
#include "rps_model.hpp"

/** @brief Classify packed RGB888 images and publish the ModelNova output
 * payloads. */
class RpsInference : public StreamNode {
public:
  enum Selector { picture };
  static std::array<uint16_t, 1> selectors;

  /** @brief Bind the model and output pool from the generated node parameters.
   */
  RpsInference(EventQueue *queue, const RpsInferenceParams &params)
      : outputs_{buffer::Output(queue), buffer::Output(queue),
                 buffer::Output(queue)},
        model_(params.hw_->model), pool_(params.outputPool) {}

  cg_status init() final {
    return model_ && pool_ ? CG_SUCCESS : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    outputs_[port].subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    if (port != 0)
      return CG_BUFFER_ERROR;
    return buffer::receiveImage(std::move(event), IMAGE_FORMAT_RGB888,
                          [&](BufferPtr frame) { return classify(frame); });
  }

private:
  cg_status classify(const BufferPtr &frame) {
    float scores[RPS_SCORE_COUNT];
    uint8_t result[RPS_RESULT_BYTES];
    uint8_t raw[RPS_RAW_OUTPUT_BYTES];
    uint32_t timeslot = 0;
    auto status = buffer::readImage(
        frame, IMAGE_FORMAT_RGB888,
        [&](const buffer::ImageMetadata &meta, const std::byte *pixels) {
          if (meta.width != RPS_IMAGE_EDGE || meta.height != RPS_IMAGE_EDGE ||
              meta.stride != RPS_IMAGE_EDGE * 3)
            return CG_BUFFER_ERROR;
          timeslot = meta.timeslot;
          return static_cast<cg_status>(
              rps_classify(*model_, reinterpret_cast<const uint8_t *>(pixels),
                           scores, result, raw));
        });
    if (status != CG_SUCCESS)
      return status;

    // The result also completes the display, which requests the next frame.
    // Queue the other recorder outputs before that completion can fire.
    status = publish(outputs_[0], timeslot, scores, sizeof(scores));
    if (status != CG_SUCCESS)
      return status;
    status = publish(outputs_[2], timeslot, raw, sizeof(raw));
    if (status != CG_SUCCESS)
      return status;
    return publish(outputs_[1], timeslot, result, sizeof(result));
  }

  cg_status publish(buffer::Output &output, uint32_t timeslot, const void *data,
                    uint32_t bytes) {
    auto payload = stream_buffer::allocate(pool_, bytes);
    if (!payload)
      return CG_MEMORY_ALLOCATION_FAILURE;
    const auto status =
        buffer::writeBuffer(payload, [&](std::byte *dest, uint32_t) {
          std::memcpy(dest, data, bytes);
          return CG_SUCCESS;
        });
    return status == CG_SUCCESS
               ? output.post(selectors[picture], timeslot, std::move(payload))
               : status;
  }

  buffer::Output outputs_[3];
  RpsModel *const model_;
  const osMemoryPoolId_t pool_;
};
