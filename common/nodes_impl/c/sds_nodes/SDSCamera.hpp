// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CameraCaptureSession.hpp"
#include "SdsPictureSource.hpp"

/** @brief Publish one typed image per request using the input chosen for the
 * run. */
class SDSCamera : public SdsPictureSource {
public:
  static std::array<uint16_t, 4> selectors;

  SDSCamera(EventQueue *queue, const SDSCameraSettings &params)
      : SdsPictureSource(queue, params, selectors), session_(params.hw_->sds),
        camera_(params.hw_->camera) {}

  cg_status init() final {
    if (!session_ || !camera_ || pictureFormat() == IMAGE_FORMAT_UNSPECIFIED)
      return CG_INIT_FAILURE;
    return SdsPictureSource::init();
  }

  void resetState() final {
    SdsPictureSource::resetState();
    sequence_ = 0;
  }

  cg_status processEvent(int port, Event &&event) final {
    if (session_->playingBack()) {
      const auto status =
          SdsPictureSource::processEvent(port, std::move(event));
      if (status != CG_SUCCESS || lastSdsStatus() != SDS_EOS || stopping())
        return status;
      finishInput();
      return EventQueue::callSyncHandler(nodeID(),
                                         Event(kStopGraph, kNormalPriority))
                 ? CG_SUCCESS
                 : CG_BUFFER_ERROR;
    }
    if (port != 0 || event.event_id != kDo)
      return reportError(CG_BUFFER_ERROR);
    if (stopping())
      return CG_SUCCESS;

    BufferPtr frame;
    const auto captureStatus = camera_->acquire(frame);
    if (stopping())
      return CG_SUCCESS;
    if (captureStatus != CG_SUCCESS)
      return reportError(static_cast<cg_status>(captureStatus));
    // Rebase the header in the exclusive DMA lease before sending it to
    // consumers.
    const auto status = buffer::writeBuffer(frame, [&](std::byte *data,
                                                      uint32_t size) {
      buffer::ImageMetadata meta{};
      const auto &playback = pictureParams();
      if (size < sizeof(meta) || size - sizeof(meta) != playback.pictureBytes)
        return CG_BUFFER_ERROR;
      std::memcpy(&meta, data, sizeof(meta));
      if (meta.width != playback.width || meta.height != playback.height ||
          uint64_t{meta.width} * buffer::bytesPerPixel(pictureFormat()) !=
              meta.stride ||
          !buffer::isValidImage(meta, pictureFormat(), size - sizeof(meta)))
        return CG_BUFFER_ERROR;
      if (!sequence_)
        firstCaptureTick_ = meta.captureTick;
      meta.sequence = ++sequence_;
      meta.timeslot =
          static_cast<uint32_t>(uint64_t{meta.captureTick - firstCaptureTick_} *
                                1000 / osKernelGetTickFreq());
      std::memcpy(data, &meta, sizeof(meta));
      return CG_SUCCESS;
    });
    return status == CG_SUCCESS ? publishPicture(std::move(frame), 0)
                                : reportError(status);
  }

private:
  SdsSession *const session_;
  CameraCaptureSession *const camera_;
  uint32_t firstCaptureTick_ = 0;
  uint32_t sequence_ = 0;
};
