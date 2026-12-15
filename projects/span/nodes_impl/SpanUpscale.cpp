// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "SpanUpscale.hpp"
#include "span_model.hpp"

namespace {
void releaseModelTile(void *) {}
}

cg_status SpanUpscale::init() {
    return hardware_->module && hardware_->playback ? CG_SUCCESS : CG_INIT_FAILURE;
}

cg_status SpanUpscale::processEvent(int port, Event&& event) {
    if (port != 0 || event.event_id != selectors[tile] ||
        !event.wellFormed<uint32_t, uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
    return event.apply<uint32_t, uint32_t, BufferPtr>(&SpanUpscale::upscale, *this);
}

cg_status SpanUpscale::upscale(uint32_t timeslot, uint32_t tileIndex, BufferPtr input) {
    if (hardware_->playback->cancel.load()) return CG_SUCCESS;
    if (!input) return CG_BUFFER_ERROR;
    constexpr size_t edge = span::inputTileEdge;
    const float *result = nullptr;
    bool lockError = false;
    const int modelStatus = input.lock_shared(lockError, [&](const RawBuffer& buffer) {
        const auto *pixels = reinterpret_cast<const float *>(buffer.buffer());
        if (!pixels || buffer.buf_size != sizeof(float) * 3U * edge * edge) return -1;
        return span::run_tile(hardware_->module, pixels, &result);
    });
    if (lockError) return CG_OS_ERROR;
    if (modelStatus) {
        spanDemoStats.model_error = modelStatus;
        return CG_BUFFER_ERROR;
    }
    if (hardware_->playback->cancel.load()) return CG_SUCCESS;

    constexpr size_t outEdge = edge * span::demoScale;
    // The model's arena stays borrowed until stitch consumes the result and acks.
    auto output = BufferPtr::create_with(sizeof(float) * 3U * outEdge * outEdge,
        UniquePtr<std::byte>(reinterpret_cast<const std::byte *>(result), releaseModelTile));
    if (!output) return CG_MEMORY_ALLOCATION_FAILURE;
    return output_.sendAsync(kNormalPriority, selectors[tileResult], timeslot, tileIndex, std::move(output))
        ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
}
