// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "EventQueue.hpp"
#include "IdentifiedNode.hpp"
#include "SdsPictureSource.hpp"
#include "SdsSession.hpp"
#include "retinaface_image.h"
#include "retinaface_sds_config.hpp"

template <typename OUT, int count>
class SdsPictureToDataflow : public GenericSource<OUT, count>, public ResettableStreamState {
public:
    SdsPictureToDataflow(FIFOBase<OUT>& output, EventQueue* queue, const SdsPictureToDataflowParams& params)
        : GenericSource<OUT, count>(output), hardware_(params.hw_), queue_(queue), request_(queue) {
        static_assert(count == 1);
    }

    ~SdsPictureToDataflow() override {
        if (ready_) osSemaphoreDelete(ready_);
    }

    cg_status init() final {
        ready_ = osSemaphoreNew(1, 0, nullptr);
        return ready_ ? CG_SUCCESS : CG_MEMORY_ALLOCATION_FAILURE;
    }

    void resetState() final {
        picture_ = {};
        while (osSemaphoreAcquire(ready_, 0) == osOK) {}
    }

    void subscribe(int port, StreamNode& destination, int destinationPort) final {
        if (port == 0) request_.subscribe(destination, destinationPort);
    }

    cg_status processEvent(int port, Event&& event) final {
        if (port == 0 && event.event_id == SdsPictureSource::selectors[SdsPictureSource::picture] &&
            event.wellFormed<uint32_t, BufferPtr>()) {
            return event.apply<uint32_t, BufferPtr>(&SdsPictureToDataflow::receivePicture, *this);
        }
        if (port == 1 && event.event_id == SdsPictureSource::selectors[SdsPictureSource::pictureEnd]) {
            return notify(CG_STOP_SCHEDULER);
        }
        if (port == 1 && (event.event_id == SdsPictureSource::selectors[SdsPictureSource::pictureError] ||
                          event.event_id == SdsPictureSource::selectors[SdsPictureSource::pictureDropped]) &&
            event.wellFormed<int32_t>()) {
            return event.apply<int32_t>([this](int32_t status) { return notify(status); });
        }
        return notify(CG_BUFFER_ERROR);
    }

    int run() final {
        // Downstream nodes have finished using the previous pixels when the
        // synchronous schedule returns here. Release the lease before requesting again.
        picture_ = {};
        const uint32_t tick = osKernelGetTickCount();
        const uint32_t started = osKernelGetSysTimerCount();
        if (!request_.sendAsync(kNormalPriority, kDo)) return CG_EVENT_QUEUE_FULL;

        const int result = waitForPicture(tick);
        auto& stats = *hardware_.stats;
        if (result == CG_STOP_SCHEDULER && !hardware_.run->stopRequested.load()) {
            hardware_.sds->endOfInput();
            stats.source_status = SDS_EOS;
        }
        if (result != CG_SUCCESS) {
            if (result != CG_STOP_SCHEDULER) stats.source_status = result;
            return result;
        }

        bool lockError = false;
        const auto* pixels = picture_.lock_shared(lockError, [](const RawBuffer& buffer) {
            if (buffer.buf_size != RETINAFACE_PIXELS * sizeof(uint16_t)) {
                return static_cast<const uint16_t*>(nullptr);
            }
            return reinterpret_cast<const uint16_t*>(buffer.buffer());
        });
        if (lockError || !pixels) return CG_BUFFER_ERROR;

        if (stats.captured) {
            const uint32_t interval = timeslot_ - stats.last_timeslot;
            if (!interval || interval > INT32_MAX || interval % framePeriodMs) return CG_BUFFER_ERROR;
            stats.dropped += interval / framePeriodMs - 1;
        } else {
            stats.first_capture_tick = tick;
        }
        stats.last_timeslot = timeslot_;
        stats.source_status = RETINAFACE_PIXELS * sizeof(uint16_t);
        ++stats.captured;
        *this->getWriteBuffer() = {pixels, started, timeslot_};
        return CG_SUCCESS;
    }

private:
    cg_status receivePicture(uint32_t timeslot, BufferPtr picture) {
        timeslot_ = timeslot;
        picture_ = std::move(picture);
        return notify(picture_ ? CG_SUCCESS : CG_BUFFER_ERROR);
    }

    cg_status notify(int status) {
        status_ = status;
        return osSemaphoreRelease(ready_) == osOK ? CG_SUCCESS : CG_OS_ERROR;
    }

    int waitForPicture(uint32_t began) {
        const uint32_t tickHz = osKernelGetTickFreq();
        const uint32_t waitTicks = (tickHz + 99) / 100;
        const uint32_t deadline = began + (retinaface_sds_timeout_seconds + 1) * tickHz;
        for (;;) {
            if (queue_->mustPause()) return CG_PAUSED_SCHEDULER;
            if (hardware_.run->stopRequested.load()) return CG_STOP_SCHEDULER;
            const auto status = osSemaphoreAcquire(ready_, waitTicks);
            if (status == osOK) {
                if (status_ != CG_SUCCESS) return status_;
                return hardware_.run->stopRequested.load() ? CG_STOP_SCHEDULER : CG_SUCCESS;
            }
            if (status != osErrorTimeout) return CG_OS_ERROR;
            if (sds_node_detail::ticksUntil(deadline) <= 0) return CG_BUFFER_UNDERFLOW;
        }
    }

    static constexpr uint32_t framePeriodMs = 100;
    const HardwareParams hardware_;
    EventQueue* const queue_;
    EventOutput request_;
    osSemaphoreId_t ready_ = nullptr;
    BufferPtr picture_;
    uint32_t timeslot_ = 0;
    int status_ = CG_SUCCESS;
};
