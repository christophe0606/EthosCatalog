// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "nodes_impl/c/NodeSupport.hpp"
#include "EventQueue.hpp"
#include "cmsis_os2.h"
#include "fbank.hpp"
#include "network.hpp"
#include "IdentifiedNode.hpp"
#include "LiveEvents.hpp"

#include <atomic>

template <typename Sample, int block>
class FeatureSender : public GenericSink<Sample, block>, public ResettableStreamState, public DrainableStreamOutput {
public:
    static std::array<uint16_t, zipformer::selectorCount> selectors;
    FeatureSender(FIFOBase<Sample> &input, EventQueue *queue, const FeatureSenderParams &)
        : GenericSink<Sample, block>(input), requests_(queue), drain_(queue) {
        static_assert(zipformer::Fbank::bands * zipformer::Fbank::chunkFrames == zipformer::encoderFeatureCount);
    }

    cg_status init() final { return filter_.initialize() ? CG_SUCCESS : CG_INIT_FAILURE; }

    void subscribe(int port, StreamNode &dst, int dstPort) final {
        if (port == 0) requests_.subscribe(dst, dstPort);
        else if (port == 1) drain_.subscribe(dst, dstPort);
    }

    cg_status processEvent(int port, Event &&event) final {
        if (port != 0 || event.event_id != selectors[zipformer::completeSelector] ||
            !outstanding_.exchange(false, std::memory_order_acq_rel)) return CG_BUFFER_ERROR;
        return CG_SUCCESS;
    }

    void resetState() final {
        filter_.reset();
        outstanding_.store(false, std::memory_order_relaxed);
        lastGap_ = zipformer_demo_stats.capture_gaps;
        head_ = pending_ = 0;
        zipformer_demo_stats.pcm_signature = 2166136261U;
        zipformer_demo_stats.token_signature = 2166136261U;
        ++epoch_;
    }

    int beginDrain() final { return sendOldest() ? CG_SUCCESS : CG_BUFFER_ERROR; }

    int waitForDrain() final {
        const uint32_t start = osKernelGetTickCount();
        const uint32_t timeout = 2U * osKernelGetTickFreq();
        while (pending_ || outstanding_.load(std::memory_order_acquire)) {
            if (!sendOldest()) return CG_BUFFER_ERROR;
            if (osKernelGetTickCount() - start >= timeout) return CG_BUFFER_ERROR;
            osDelay(1);
        }
        // Every token event has reached the LCD handler before the last ACK.
        // This marker waits for its most recent snapshot to be presented.
        signal_.status.store(zipformer::DrainSignal::pending, std::memory_order_relaxed);
        if (!drain_.sendAsync(kNormalPriority, selectors[zipformer::drainSelector],
                uint64_t(reinterpret_cast<uintptr_t>(&signal_)))) return CG_BUFFER_ERROR;
        for (;;) {
            const int status = signal_.status.load(std::memory_order_acquire);
            if (status != zipformer::DrainSignal::pending) return status;
            if (osKernelGetTickCount() - start >= timeout) return CG_BUFFER_ERROR;
            osDelay(1);
        }
    }

    int run() final {
        auto &stats = zipformer_demo_stats;
        const uint32_t started = osKernelGetSysTimerCount();
        if (!sendOldest()) return CG_BUFFER_ERROR;
        if (lastGap_ != stats.capture_gaps) {
            filter_.reset();
            lastGap_ = stats.capture_gaps;
            ++epoch_;
        }
        const auto *samples = this->getReadBuffer();
        ++stats.captures;
#if defined(STREAM_APP_USES_SDS_SESSION)
        uint32_t signature = stats.pcm_signature;
        for (int i = 0; i < block; ++i) signature = (signature ^ uint16_t(samples[i])) * 16777619U;
        stats.pcm_signature = signature;
#endif
        size_t processed = 0;
        while (processed < block) {
            processed += filter_.accept(samples + processed, block - processed);
            if (filter_.ready()) {
                ++stats.windows;
                if (pending_ == windows_.size()) {
                    ++stats.dropped_windows;
                    ++epoch_;
                } else {
                    auto &window = windows_[(head_ + pending_) % windows_.size()];
                    std::memcpy(window.features.data(), filter_.features(), sizeof(window.features));
                    window.epoch = epoch_;
                    window.readyTick = started;
                    ++pending_;
                }
                filter_.release();
            }
        }
        if (!sendOldest()) return CG_BUFFER_ERROR;
        if (pending_ > stats.pending_peak) stats.pending_peak = pending_;
        const uint32_t elapsed = osKernelGetSysTimerCount() - started;
        if (elapsed > stats.frontend_max_ticks) stats.frontend_max_ticks = elapsed;
        return CG_SUCCESS;
    }

private:
    bool sendOldest() {
        if (!pending_ || outstanding_.load(std::memory_order_acquire)) return true;
        const auto &window = windows_[head_];
        flight_ = window;
        outstanding_.store(true, std::memory_order_release);
        if (!requests_.sendAsync(kNormalPriority, selectors[zipformer::windowSelector],
                uint64_t(reinterpret_cast<uintptr_t>(&flight_)))) return false;
        ++zipformer_demo_stats.submitted;
        head_ = (head_ + 1) % windows_.size();
        --pending_;
        return true;
    }

    EventOutput requests_, drain_;
    zipformer::DrainSignal signal_;
    zipformer::Fbank filter_;
    // This graph has one feature publisher. Keep its window storage outside
    // the C++ heap. A slot is written in full before it is submitted.
    inline static std::array<zipformer::FeatureWindow, 3> windows_ __attribute__((section(".bss.zipformer_cpu")));
    inline static zipformer::FeatureWindow flight_ __attribute__((section(".bss.zipformer_cpu")));
    std::atomic<bool> outstanding_{false};
    uint32_t head_ = 0, pending_ = 0, epoch_ = 0, lastGap_ = 0;
};
