// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_sizes.h"

#if defined(STREAM_APP_USES_SDS_SESSION)
#include "hardware_params.h"
#include "RTE_Components.h"
#include CMSIS_device_header
#include "sds_nodes/SdsSession.hpp"
#include "sdsio_client.h"
#include "stream_init.hpp"

extern "C" {
volatile ZipformerSdsReport zipformer_sds_reports[4];
}

namespace {
alignas(32) uint8_t replayBuffer[16384] __attribute__((section(".bss.zipformer_cpu")));
SdsSession::Endpoint replay{"Zipformer_In", replayBuffer, sizeof(replayBuffer)};

class ZipformerSdsHardware final : public StreamRunService {
public:
    explicit ZipformerSdsHardware(StreamRunState &run) : session(&replay, nullptr, 0, run) {}

    int prepareRun() override {
        for (;;) {
            const uint32_t flags = exchange();
            if (flags & SDS_FLAG_RESET) NVIC_SystemReset();
            if (flags & SDS_FLAG_TERMINATE) return terminate();
            if (sdsState == SDS_STATE_STOP_DONE || !(flags & SDS_FLAG_ALIVE)) {
                sdsState = SDS_STATE_INACTIVE;
            } else {
                sdsState = SDS_STATE_CONNECTED;
                if (flags & SDS_FLAG_START) {
                    if (!(flags & SDS_FLAG_PLAYBACK)) {
                        sdsFlagsModify(0, SDS_FLAG_START);
                    } else {
                        const int status = session.startPattern();
                        if (status == SDS_OK) {
                            start_ = snapshot();
                            zipformer_demo_stats.pending_peak = 0;
                            zipformer_demo_stats.processing_max_ticks = 0;
                            zipformer_demo_stats.latency_max_ticks = 0;
                            zipformer_demo_stats.display_latency_max_ticks = 0;
                            return CG_SUCCESS;
                        }
                        const int close = session.finishPattern();
                        if (close != SDS_OK) return close;
                    }
                }
            }
            osDelay((osKernelGetTickFreq() + 9) / 10);
        }
    }

    int poll() override {
        const uint32_t flags = exchange();
        constexpr uint32_t running = SDS_FLAG_ALIVE | SDS_FLAG_START;
        if (transportError_) return CG_BUFFER_ERROR;
        return (flags & running) != running || (flags & (SDS_FLAG_RESET | SDS_FLAG_TERMINATE))
            ? CG_STOP_SCHEDULER : CG_SUCCESS;
    }

    int finishRun(int result) override {
        const int close = session.finishPattern();
        const uint32_t sequence = session.recordingSequence();
        if (sequence) record(sequence, result, close);
        if (sdsFlags & SDS_FLAG_RESET) NVIC_SystemReset();
        if (close != SDS_OK) return close;
        if (sdsFlags & SDS_FLAG_TERMINATE) return terminate();
        return result == CG_STOP_SCHEDULER ? CG_SUCCESS : result;
    }

    SdsSession session;

private:
    static ZipformerSdsReport snapshot() {
        const auto &stats = zipformer_demo_stats;
        ZipformerSdsReport report{};
        report.records = stats.captures;
        report.windows = stats.windows;
        report.completed = stats.completed;
        report.dropped_windows = stats.dropped_windows;
        report.tokens = stats.total_tokens;
        report.lcd_frames = stats.displayed;
        report.lcd_scrolls = stats.scrolls;
        report.processing_ticks = stats.processing_ticks;
        report.processing_deadline_misses = stats.processing_deadline_misses;
        report.predictor_requests = stats.predictor_requests;
        report.predictor_cache_hits = stats.predictor_cache_hits;
        return report;
    }

    void record(uint32_t sequence, int result, int close) const {
        const auto end = snapshot();
        auto &report = zipformer_sds_reports[(sequence - 1U) % 4U];
        report.last_timeslot_ms = session.timing().timeslot;
        report.records = end.records - start_.records;
        report.windows = end.windows - start_.windows;
        report.completed = end.completed - start_.completed;
        report.dropped_windows = end.dropped_windows - start_.dropped_windows;
        report.tokens = end.tokens - start_.tokens;
        report.lcd_frames = end.lcd_frames - start_.lcd_frames;
        report.lcd_scrolls = end.lcd_scrolls - start_.lcd_scrolls;
        report.pending_peak = zipformer_demo_stats.pending_peak;
        report.processing_ticks = end.processing_ticks - start_.processing_ticks;
        report.processing_deadline_misses = end.processing_deadline_misses - start_.processing_deadline_misses;
        report.predictor_requests = end.predictor_requests - start_.predictor_requests;
        report.predictor_cache_hits = end.predictor_cache_hits - start_.predictor_cache_hits;
        report.processing_max_ticks = zipformer_demo_stats.processing_max_ticks;
        report.latency_max_ticks = zipformer_demo_stats.latency_max_ticks;
        report.display_latency_max_ticks = zipformer_demo_stats.display_latency_max_ticks;
        report.pcm_signature = zipformer_demo_stats.pcm_signature;
        report.token_signature = zipformer_demo_stats.token_signature;
        report.epoch = zipformer_demo_stats.epoch;
        for (unsigned i = 0; i < 8; ++i) report.first_features[i] = zipformer_demo_stats.first_features[i];
        report.result = result == CG_STOP_SCHEDULER ? CG_SUCCESS : result;
        report.close_result = close;
        report.sequence = sequence;
    }

    uint32_t exchange() {
        transportError_ = sdsExchange() == SDS_ERROR_IO;
        return sdsFlags;
    }

    static int terminate() {
        sdsFlagsModify(0, SDS_FLAG_TERMINATE | SDS_FLAG_START);
        sdsExchange();
        return CG_STOP_SCHEDULER;
    }

    ZipformerSdsReport start_{};
    bool transportError_ = false;
};
}

int hardware_params_init_sds(HardwareParams &params) {
    if (!params.run) return SDS_ERROR_PARAMETER;
    int error;
    while ((error = sdsInit(nullptr)) == SDS_ERROR_IO) {
        // SDS can leave the USB client open after waiting for host enumeration.
        error = sdsioClientUninit();
        if (error != SDS_OK) return error;
        osDelay((osKernelGetTickFreq() + 3) / 4);
    }
    if (error != SDS_OK) return error;
    static ZipformerSdsHardware service(*params.run);
    params.sds = &service.session;
    params.streamService = &service;
    return SDS_OK;
}

void hardware_params_uninit_sds(HardwareParams &params) {
    if (!params.sds) return;
    params.sds->close();
    sdsUninit();
}
#endif
