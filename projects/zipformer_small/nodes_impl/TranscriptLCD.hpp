// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "nodes_impl/c/NodeSupport.hpp"
#include "board_nodes.h"
#include "cmsis_os2.h"
#include "LiveEvents.hpp"
#include "token_pieces.hpp"
#include "transcript.hpp"

#include <atomic>
#include <iterator>

class TranscriptLCD : public StreamNode {
public:
    static std::array<uint16_t, zipformer::selectorCount> selectors;
    explicit TranscriptLCD(const TranscriptLCDParams &params) : hardware_(params.hw_) {}

    cg_status init() final {
        if (!hardware_->framebuffers[0] || !hardware_->framebuffers[1]) return CG_INIT_FAILURE;
        mailbox_ = osMessageQueueNew(1, sizeof(Snapshot), nullptr);
        if (!mailbox_) return CG_INIT_FAILURE;
        osThreadAttr_t attributes{};
        attributes.name = "Transcript LCD";
        attributes.attr_bits = osThreadJoinable;
        attributes.stack_size = 4096;
        attributes.priority = osPriorityNormal;
        worker_ = osThreadNew(workerEntry, this, &attributes);
        return worker_ ? CG_SUCCESS : CG_INIT_FAILURE;
    }

    ~TranscriptLCD() {
        stopping_.store(true, std::memory_order_release);
        if (worker_) osThreadJoin(worker_);
        if (mailbox_) osMessageQueueDelete(mailbox_);
    }

    cg_status processEvent(int port, Event &&event) final {
        if (port == 1 && event.event_id == selectors[zipformer::drainSelector] && event.wellFormed<uint64_t>()) {
            auto &signal = *reinterpret_cast<zipformer::DrainSignal *>(static_cast<uintptr_t>(event.get<uint64_t>()));
            signal.status.store(waitForPresent(), std::memory_order_release);
            return CG_SUCCESS;
        }
        if (port != 0 || event.event_id != selectors[zipformer::tokensSelector] ||
            !event.wellFormed<uint64_t>())
            return CG_BUFFER_ERROR;
        const int displayError = error_.load(std::memory_order_acquire);
        if (displayError) return static_cast<cg_status>(displayError);
        const auto &batch = *reinterpret_cast<const zipformer::TokenBatch *>(static_cast<uintptr_t>(event.get<uint64_t>()));
        if (batch.count > batch.tokens.size()) return CG_BUFFER_ERROR;
        bool changed = false;
        for (uint32_t i = 0; i < batch.count; ++i) {
            const auto token = batch.tokens[i];
            if (token >= std::size(zipformer::tokenPieces)) return CG_BUFFER_ERROR;
            changed = transcript_.append(zipformer::tokenPieces[token]) || changed;
        }
        if (!changed) return CG_SUCCESS;
        const Snapshot snapshot{transcript_, batch.readyTick, ++published_};
        auto status = osMessageQueuePut(mailbox_, &snapshot, 0, 0);
        if (status == osErrorResource) {
            // The event worker owns the full transcript. Only an old render
            // request is replaced, and every recognized token stays in order.
            Snapshot older;
            osMessageQueueGet(mailbox_, &older, nullptr, 0);
            status = osMessageQueuePut(mailbox_, &snapshot, 0, 0);
        }
        return status == osOK ? CG_SUCCESS : CG_BUFFER_ERROR;
    }

private:
    struct Snapshot {
        zipformer::Transcript transcript;
        uint32_t readyTick, generation;
    };
    static_assert(std::is_trivially_copyable_v<Snapshot>);
    static void workerEntry(void *context) { static_cast<TranscriptLCD *>(context)->render(); }

    int waitForPresent() const {
        const uint32_t start = osKernelGetTickCount();
        const uint32_t timeout = std::max(osKernelGetTickFreq() / 4U, 1U);
        while (presented_.load(std::memory_order_acquire) != published_) {
            if (const int error = error_.load(std::memory_order_acquire)) return error;
            if (osKernelGetTickCount() - start >= timeout) return CG_BUFFER_ERROR;
            osDelay(1);
        }
        return CG_SUCCESS;
    }

    void render() {
        Snapshot snapshot;
        unsigned back = 1;
        const auto wait = std::max(osKernelGetTickFreq() / 20U, 1U);
        while (!stopping_.load(std::memory_order_acquire)) {
            if (osMessageQueueGet(mailbox_, &snapshot, nullptr, wait) != osOK) continue;
            auto *frame = hardware_->framebuffers[back];
            snapshot.transcript.render(frame);
            const int status = lcd_present(frame);
            if (status) {
                zipformer_demo_stats.display_error = status;
                error_.store(status, std::memory_order_release);
                return;
            }
            back ^= 1;
            ++zipformer_demo_stats.displayed;
            zipformer_demo_stats.scrolls = snapshot.transcript.scrollCount();
            zipformer_demo_stats.lines = snapshot.transcript.lineCount();
            zipformer_demo_stats.front_buffer = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(frame));
            const uint32_t latency = osKernelGetSysTimerCount() - snapshot.readyTick;
            if (latency > zipformer_demo_stats.display_latency_max_ticks)
                zipformer_demo_stats.display_latency_max_ticks = latency;
            presented_.store(snapshot.generation, std::memory_order_release);
        }
    }

    HardwareParams *hardware_;
    zipformer::Transcript transcript_;
    osMessageQueueId_t mailbox_ = nullptr;
    osThreadId_t worker_ = nullptr;
    std::atomic<bool> stopping_{false};
    std::atomic<int> error_{0};
    uint32_t published_ = 0;
    std::atomic<uint32_t> presented_{0};
};
