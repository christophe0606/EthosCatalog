// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"
#include "app_sizes.h"
#ifdef STREAM_APP_USES_SDS_SESSION
#include "sds_nodes/SdsRunService.hpp"
#include "nodes_impl/waveform_display.hpp"
#include <cstdio>
#include <iterator>

namespace {
#ifdef STREAM_APP_USES_SDS_PLAYBACK
alignas(32) uint8_t replayBuffer[16384];
SdsSession::Endpoint replay{"Dtln_In", replayBuffer, sizeof(replayBuffer)};
#endif
#ifdef STREAM_APP_USES_SDS_RECORDER
alignas(32) uint8_t recordBuffer[16384];
SdsSession::Endpoint recorders[]{{"Dtln_Out", recordBuffer, sizeof(recordBuffer)}};
#endif

class DtlnSdsHardware final : public SdsRunService {
public:
    DtlnSdsHardware(SdsSession::Endpoint* input, SdsSession::Endpoint* outputs, size_t outputCount)
        : SdsRunService(input, outputs, outputCount, Config{100, dtln::waveform::talkFlags}) {}

    void bind(HardwareParams& hardware) { hardware_ = &hardware; }
    DtlnPlaybackMetadata playback;

private:
    void onHostFlags(uint32_t flags) override { playback.flags.store(flags); }
    void onResetRequested() override { hardware_params_reset_board(); }
    void onRunStarted() override { *hardware_->stats = {}; }

    void onRunFinished(int result, int close) override {
        const auto& stats = *hardware_->stats;
        printf("DTLN SDS playback result=%d close=%d hops=%lu last_timeslot=%lu\n",
               result, close, static_cast<unsigned long>(stats.stage2_calls),
               static_cast<unsigned long>(session().timing().timeslot));
        printf("DTLN SDS display lcd_frames=%lu lcd_error=%ld\n",
               static_cast<unsigned long>(stats.lcd_frames),
               static_cast<long>(stats.lcd_error));
        if (stats.speaker_error) {
            printf("DTLN speaker error=%ld\n", static_cast<long>(stats.speaker_error));
            hardware_params_uninit_speaker(hardware_);
            hardware_params_init_speaker(hardware_);
        }
    }

    int runResult(int result) override {
        if (result == CG_INIT_FAILURE || result == CG_MEMORY_ALLOCATION_FAILURE || result == CG_RESUME_FAILURE) {
            return result;
        }
        return CG_SUCCESS;
    }

    HardwareParams* hardware_ = nullptr;
};
}

int hardware_params_init_sds(HardwareParams& params)
{
    if (params.sds) return SDS_OK;

    static DtlnSdsHardware hardware(
#ifdef STREAM_APP_USES_SDS_PLAYBACK
        &replay,
#else
        nullptr,
#endif
#ifdef STREAM_APP_USES_SDS_RECORDER
        recorders, std::size(recorders)
#else
        nullptr, 0
#endif
    );
    const int status = hardware.init(params.run);
    if (status != SDS_OK) return status;
    hardware.bind(params);
    params.sds = &hardware.session();
    params.playback = &hardware.playback;
    params.streamService = &hardware;
    return SDS_OK;
}

void hardware_params_uninit_sds(HardwareParams& params)
{
    if (!params.sds) return;
    static_cast<SdsRunService*>(params.streamService)->uninit();
    params.sds = nullptr;
    params.playback = nullptr;
    params.streamService = nullptr;
}
#endif
