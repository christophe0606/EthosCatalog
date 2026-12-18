// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AudioFrameEvent.hpp"
#include "BufferEvent.hpp"
#include "IdentifiedNode.hpp"
#include "StreamRunState.hpp"
#include "sds_nodes/SdsSession.hpp"

#include <atomic>

/** @brief Bridge the dataflow thread to the recorder via one in-flight frame.
 */
template <typename In, int inputSamples>
class SendToNode final : public GenericSink<In, inputSamples>,
                         public ResettableStreamState,
                         public DrainableStreamOutput {
  static_assert(std::is_same_v<In, int16_t>);
  static_assert(inputSamples == sds_audio::frameSamples);

public:
  SendToNode(FIFOBase<In> &input, EventQueue *queue,
             const SendToNodeParams &params)
      : GenericSink<In, inputSamples>(input),
        session_(params.hw_ ? params.hw_->sds : nullptr), run_(params.run_),
        pool_(params.payloadPool), timeoutTicks_(params.timeoutTicks),
        queue_(queue), output_(queue) {}

  cg_status init() final {
    return session_ && run_ && pool_ && queue_ &&
                   sds_timing::Deadline::supportsInterval(timeoutTicks_)
               ? CG_SUCCESS
               : CG_INIT_FAILURE;
  }

  void subscribe(int port, StreamNode &dst, int dstPort) final {
    if (port == 0)
      output_.subscribe(dst, dstPort);
  }

  cg_status processEvent(int port, Event &&event) final {
    // The empty ACK is a single empty cg_value in the SDK's event variant.
    const auto *value = std::get_if<cg_value>(&event.data);
    if (port != 0 || event.event_id != kDo || !value || *value ||
        !outstanding_.exchange(false, std::memory_order_acq_rel))
      return CG_BUFFER_ERROR;
    return CG_SUCCESS;
  }

  int run() final {
    if (queue_->mustPause())
      return CG_PAUSED_SCHEDULER;
    if (run_->stopRequested.load() || queue_->mustEnd())
      return CG_STOP_SCHEDULER;
    const auto &timing = session_->timing();
    if (!timing.started)
      return CG_BUFFER_ERROR;
    const uint32_t timeslot = timing.timeslot;

    auto payload = stream_buffer::allocate(pool_, sds_audio::frameBytes);
    if (!payload)
      return CG_MEMORY_ALLOCATION_FAILURE;
    // A zero-length borrow leaves the FIFO read pending until enqueue accepts
    // it.
    const auto *samples = this->getReadBuffer(0);
    const auto copy =
        buffer::writeBuffer(payload, [&](std::byte *data, uint32_t size) {
          if (size != sds_audio::frameBytes)
            return CG_BUFFER_ERROR;
          std::memcpy(data, samples, size);
          return CG_SUCCESS;
        });
    if (copy != CG_SUCCESS)
      return copy;

    // The event worker may ACK before enqueue returns.
    if (outstanding_.exchange(true, std::memory_order_acq_rel))
      return CG_BUFFER_ERROR;
    const auto deadline = sds_timing::Deadline::after(timeoutTicks_);
    const auto sent =
        sds_audio::sendFrame(output_, timeslot, std::move(payload));
    if (sent != CG_SUCCESS) {
      outstanding_.store(false, std::memory_order_release);
      return queue_->mustPause() ? CG_PAUSED_SCHEDULER : sent;
    }
    this->getReadBuffer();
    // Let an accepted frame finish on ordinary host Stop. Sleeping lets the
    // lower-priority event worker run before the next source firing.
    return waitForAck(deadline);
  }

  /** @brief Clear a failed or cancelled exchange while both workers are parked.
   */
  void resetState() final {
    outstanding_.store(false, std::memory_order_relaxed);
  }

  int beginDrain() final { return CG_SUCCESS; }

  int waitForDrain() final {
    return waitForAck(sds_timing::Deadline::after(timeoutTicks_));
  }

private:
  cg_status waitForAck(sds_timing::Deadline deadline) const {
    while (outstanding_.load(std::memory_order_acquire)) {
      if (queue_->mustPause())
        return CG_PAUSED_SCHEDULER;
      if (queue_->mustEnd() || deadline.remaining() <= 0)
        return CG_BUFFER_ERROR;
      if (osDelay(1) != osOK)
        return CG_OS_ERROR;
    }
    return CG_SUCCESS;
  }

  SdsSession *const session_;
  StreamRunState *const run_;
  const osMemoryPoolId_t pool_;
  const uint32_t timeoutTicks_;
  EventQueue *const queue_;
  EventOutput output_;
  std::atomic<bool> outstanding_{false};
};
