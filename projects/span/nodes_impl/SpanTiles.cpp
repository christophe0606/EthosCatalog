// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "SpanTiles.hpp"

namespace {
alignas(32) float input[3U * span::inputTileEdge * span::inputTileEdge]
    __attribute__((section(".bss.ai_pool")));
void releaseTile(void *) {}
}

cg_status SpanTiles::init() {
    return hardware_->playback && span::TileGeometry{span::demoScale, hardware_->input_edge}.valid()
        ? CG_SUCCESS : CG_INIT_FAILURE;
}

cg_status SpanTiles::processEvent(int port, Event&& event) {
    if (port == 0 && event.event_id == selectors[picture] && event.wellFormed<uint32_t, BufferPtr>())
        return event.apply<uint32_t, BufferPtr>(&SpanTiles::beginFrame, *this);
    if (port == 1) return processStatus(std::move(event));
    if (port == 2 && event.event_id == selectors[nextTile]) return sendTile();
    return CG_BUFFER_ERROR;
}

cg_status SpanTiles::processStatus(Event&& event) {
    if (event.event_id == selectors[pictureEnd] && !frame_) {
        osThreadFlagsSet(hardware_->playback->supervisor, span::replayFinished);
        return CG_SUCCESS;
    }
    if ((event.event_id == selectors[pictureError] || event.event_id == selectors[pictureDropped]) &&
        event.wellFormed<int32_t>()) {
        return event.apply<int32_t>([&](int32_t status) { hardware_->playback->fail(status); });
    }
    return CG_BUFFER_ERROR;
}

cg_status SpanTiles::beginFrame(uint32_t timeslot, BufferPtr pixels) {
    if (hardware_->playback->cancel.load()) return CG_SUCCESS;
    if (!pixels || frame_) return CG_BUFFER_ERROR;
    frame_ = std::move(pixels);
    timeslot_ = timeslot;
    tileIndex_ = 0;
    ++spanDemoStats.received_frames;
    spanDemoStats.processing_start_tick = osKernelGetTickCount();
    return sendTile();
}

cg_status SpanTiles::sendTile() {
    if (hardware_->playback->cancel.load()) return CG_SUCCESS;
    if (!frame_) return CG_BUFFER_ERROR;

    const span::TileGeometry geometry{span::demoScale, hardware_->input_edge};
    const unsigned n = geometry.tilesPerAxis();
    const auto index = tileIndex_++;
    if (index >= n * n) return CG_BUFFER_ERROR;
    bool lockError = false;
    const bool sampled = frame_.lock_shared(lockError, [&](const RawBuffer& buffer) {
        const auto *bytes = reinterpret_cast<const uint8_t *>(buffer.buffer());
        return bytes && buffer.buf_size == 3U * geometry.inputEdge * geometry.inputEdge &&
            span::sampleTile(geometry, bytes, index / n, index % n, input);
    });
    if (lockError || !sampled) return lockError ? CG_OS_ERROR : CG_BUFFER_ERROR;
    // Stitch sends the next request only after inference has released this tile.
    auto tileBuffer = BufferPtr::create_with(sizeof(input),
        UniquePtr<std::byte>(reinterpret_cast<std::byte *>(input), releaseTile));
    if (!tileBuffer) return CG_MEMORY_ALLOCATION_FAILURE;
    if (tileIndex_ == n * n) frame_ = {};
    return output_.sendAsync(kNormalPriority, selectors[tile], timeslot_, index, std::move(tileBuffer))
        ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
}
