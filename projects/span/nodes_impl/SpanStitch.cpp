// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "SpanStitch.hpp"

namespace {
constexpr auto geometryMax = span::largeGeometry;
constexpr size_t pictureCapacity = 3U * geometryMax.outputEdge() * geometryMax.outputEdge();
alignas(32) std::byte rgb[pictureCapacity] __attribute__((section(".bss.span_frames")));
alignas(32) span::TileStitcher::Pixel strip[geometryMax.stripPixels()] __attribute__((section(".bss.ai_pool")));
std::atomic<bool> borrowed{false};

void releasePicture(void *) { borrowed.store(false); }
}

cg_status SpanStitch::init() {
    return hardware_->playback && span::TileGeometry{span::demoScale, hardware_->input_edge}.valid()
        ? CG_SUCCESS : CG_INIT_FAILURE;
}

cg_status SpanStitch::processEvent(int port, Event&& event) {
    if (port != 0 || event.event_id != selectors[tileResult] ||
        !event.wellFormed<uint32_t, uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
    return event.apply<uint32_t, uint32_t, BufferPtr>(&SpanStitch::addTile, *this);
}

cg_status SpanStitch::addTile(uint32_t timeslot, uint32_t index, BufferPtr tile) {
    if (hardware_->playback->cancel.load()) return CG_SUCCESS;
    if (!tile || index != nextIndex_) return CG_BUFFER_ERROR;
    const span::TileGeometry geometry{span::demoScale, hardware_->input_edge};
    const size_t bytes = 3U * geometry.outputEdge() * geometry.outputEdge();
    if (index == 0) {
        if (frame_ || borrowed.exchange(true)) return CG_BUFFER_ERROR;
        frame_ = UniquePtr<std::byte>(rgb, releasePicture);
        timeslot_ = timeslot;
        if (!stitcher_.reset(geometry, strip, geometryMax.stripPixels(),
                             reinterpret_cast<uint8_t *>(rgb), bytes)) return CG_BUFFER_ERROR;
    }
    if (timeslot != timeslot_) return CG_BUFFER_ERROR;
    constexpr size_t edge = geometryMax.outputTileEdge();
    bool lockError = false;
    const bool added = tile.lock_shared(lockError, [&](const RawBuffer& buffer) {
        const auto *pixels = reinterpret_cast<const float *>(buffer.buffer());
        return pixels && buffer.buf_size == sizeof(float) * 3U * edge * edge && stitcher_.add(pixels);
    });
    if (lockError || !added) return lockError ? CG_OS_ERROR : CG_BUFFER_ERROR;
    ++nextIndex_;

    const unsigned n = geometry.tilesPerAxis();
    if (nextIndex_ < n * n) {
        return nextTile_.sendAsync(kNormalPriority, selectors[nextTile]) ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
    }
    if (!stitcher_.complete()) return CG_BUFFER_ERROR;
    nextIndex_ = 0;
    ++spanDemoStats.reconstructed_frames;
    spanDemoStats.last_processing_ticks = osKernelGetTickCount() - spanDemoStats.processing_start_tick;
    auto result = BufferPtr::create_with(bytes, std::move(frame_));
    if (!result) return CG_MEMORY_ALLOCATION_FAILURE;
    return picture_.sendAsync(kNormalPriority, selectors[picture], timeslot, std::move(result))
        ? CG_SUCCESS : CG_EVENT_QUEUE_FULL;
}
