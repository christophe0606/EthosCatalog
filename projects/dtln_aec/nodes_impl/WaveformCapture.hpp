// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../../common/nodes_impl/c/NodeSupport.hpp"
#include "EventQueue.hpp"
#include "IdentifiedNode.hpp"
#include "peripherals.hpp"
#include "waveform_display.hpp"

template<typename MIC, int nm, typename OUT, int no>
class WaveformCapture : public GenericSink<MIC, nm>, public ResettableStreamState, public ContextSwitch,
                        public DrainableStreamOutput {
public:
    enum Selector { waveform, finalWaveform };
    static std::array<uint16_t, 2> selectors;

    WaveformCapture(FIFOBase<MIC>& microphone, FIFOBase<OUT>& output, EventQueue* queue,
                    const WaveformCaptureParams& params)
        : GenericSink<MIC, nm>(microphone), output_(output), events_(queue),
          playback_(params.hw_->playback), lcd_(params.hw_->lcd) {
        static_assert(nm == DTLN_AUDIO_HOP_SAMPLES && no == nm);
    }

    ~WaveformCapture() override {
        if (completion_) {
            lcd_->drained = nullptr;
            osSemaphoreDelete(completion_);
        }
    }

    cg_status init() final {
        if (!lcd_ || lcd_->drained) return CG_INIT_FAILURE;
        snapshot_ = wrap(snapshotStorage_);
        completion_ = osSemaphoreNew(1, 0, nullptr);
        if (!snapshot_ || !completion_) return CG_MEMORY_ALLOCATION_FAILURE;
        lcd_->drained = completion_;
        offerPeriod_ = (osKernelGetTickFreq() + displayFps - 1) / displayFps;
        return CG_SUCCESS;
    }

    void resetState() final {
        dtln::waveform::reset(history_);
    }

    int pause() final { return CG_SUCCESS; }

    int resume() final {
        lastOfferTick_ = osKernelGetTickCount() - offerPeriod_;
        return CG_SUCCESS;
    }

    void subscribe(int port, StreamNode& destination, int destPort) final {
        if (port == 0) events_.subscribe(destination, destPort);
    }

    int run() final {
        const auto* microphone = this->getReadBuffer();
        dtln::waveform::append(history_, microphone, output_.getReadBuffer(no));

        const uint32_t now = osKernelGetTickCount();
        // A queued or rendering event owns another reference. Skip this offer while it is busy.
        if (now - lastOfferTick_ < offerPeriod_ || snapshot_.use_count() != 1) return CG_SUCCESS;

        bool lockError = false;
        const bool copied = snapshot_.lock(lockError, [&](bool shared, RawBuffer& buffer) {
            if (shared) return false;
            history_.playbackFlags = playback_ ? playback_->flags.load() : 0;
            std::memcpy(buffer.buffer(), &history_, sizeof(history_));
            return true;
        });
        if (!lockError && copied) {
            lastOfferTick_ = now;
            events_.sendAsync(kLowPriority, selectors[waveform], BufferPtr{snapshot_});
        }
        return CG_SUCCESS;
    }

    int beginDrain() final {
        // The dataflow is finished. Move the final history into an event without copying its bytes.
        history_.playbackFlags = playback_ ? playback_->flags.load() : 0;
        auto final = wrap(history_);
        drainPending_ = final && events_.sendAsync(kLowPriority, selectors[finalWaveform], std::move(final));
        return drainPending_ ? CG_SUCCESS : CG_OS_ERROR;
    }

    int waitForDrain() final {
        if (!drainPending_) return CG_SUCCESS;
        drainPending_ = false;
        const auto timeout = (uint64_t{550} * osKernelGetTickFreq() + 999) / 1000;
        return osSemaphoreAcquire(completion_, timeout) == osOK ? CG_SUCCESS : CG_OS_ERROR;
    }

private:
    static BufferPtr wrap(dtln::waveform::History& storage) {
        // The graph owns the static payload storage. Stream owns the event references and lock.
        return BufferPtr::create_with(uint32_t{sizeof(storage)}, UniquePtr<std::byte>(&storage, [](void*) {}));
    }

    static constexpr unsigned displayFps = 10;
    static_assert(std::is_trivially_copyable_v<dtln::waveform::History>);
    inline static dtln::waveform::History history_{}, snapshotStorage_{};

    FIFOBase<OUT>& output_;
    const DtlnPlaybackMetadata* playback_;
    DtlnLcd* const lcd_;
    EventOutput events_;
    BufferPtr snapshot_;
    osSemaphoreId_t completion_ = nullptr;
    bool drainPending_ = false;
    uint32_t offerPeriod_ = 0;
    uint32_t lastOfferTick_ = 0;
};

// The generated scheduler defines and initializes the selector table.
template<>
std::array<uint16_t, 2> WaveformCapture<float, DTLN_AUDIO_HOP_SAMPLES, float, DTLN_AUDIO_HOP_SAMPLES>::selectors;
