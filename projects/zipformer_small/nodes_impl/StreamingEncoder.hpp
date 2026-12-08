// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "nodes_impl/c/NodeSupport.hpp"
#include "EventQueue.hpp"
#include "cmsis_os2.h"
#include "network.hpp"
#include "LiveEvents.hpp"

class StreamingEncoder : public StreamNode {
public:
    static std::array<uint16_t, zipformer::selectorCount> selectors;
    StreamingEncoder(EventQueue *queue, const StreamingEncoderParams &) : encoded_(queue) {}

    void subscribe(int port, StreamNode &dst, int dstPort) final {
        if (port == 0) encoded_.subscribe(dst, dstPort);
    }

    cg_status processEvent(int port, Event &&event) final {
        using namespace zipformer;
        if (port != 0 || event.event_id != selectors[zipformer::windowSelector] ||
            !event.wellFormed<uint64_t>())
            return CG_BUFFER_ERROR;
        const auto &window = *reinterpret_cast<const FeatureWindow *>(static_cast<uintptr_t>(event.get<uint64_t>()));
        output_.started = osKernelGetSysTimerCount();
        output_.epoch = window.epoch;
        output_.readyTick = window.readyTick;
        if (epoch_ != window.epoch) {
            resetEncoder();
            epoch_ = window.epoch;
            zipformer_demo_stats.epoch = epoch_;
            for (unsigned i = 0; i < 8; ++i) {
                zipformer_demo_stats.first_features[i] = window.features[i * encoderFeatureCount / 8];
            }
        }
        const int error = encode(window.features.data(), output_.frames.data());
        if (error) return static_cast<cg_status>(error);
        return encoded_.sendAsync(kNormalPriority, selectors[encodedSelector],
                   uint64_t(reinterpret_cast<uintptr_t>(&output_))) ? CG_SUCCESS : CG_BUFFER_ERROR;
    }

private:
    EventOutput encoded_;
    uint32_t epoch_ = UINT32_MAX;
    zipformer::EncodedWindow output_;
};
