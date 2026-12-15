// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
// Execute production event nodes with a deterministic queue and mock DMA/LCD.
#include "CameraCapture.hpp"
#include "ImageFrameClock.hpp"
#include "Rgb565CenterCrop.hpp"
#include "Rgb888ToGrayInt8.hpp"
#include "NonMaximumSuppression.hpp"
#include "FaceInference.hpp"
#include "FaceDecode.hpp"
#include "FaceDisplay.hpp"
#include <cassert>
#include <cstdio>
#include <deque>
#include <memory_resource>

std::pmr::synchronized_pool_resource pool;
void* EventQueue::handlerData = nullptr;
EventQueue::AppHandler EventQueue::handler = nullptr;
std::atomic<bool> EventQueue::handlerReady_ = false;
uint32_t test_tick;
extern "C" { volatile uint32_t camera_frames, camera_errors, camera_timeouts; }

namespace {
struct TestPool {
    std::byte* storage = nullptr;
    uint32_t count = 0, bytes = 0, used = 0;
};

// Pools in this graph need at most three blocks each.
std::array<TestPool, 4> pools;
uint32_t poolsCreated = 0;
CameraCaptureSession camera;
StreamStats stats{};
unsigned captures, presents, presentMs = 50;
int captureError, inferenceError, displayError;
bool cameraInitialized;
uint16_t* previousLcd;
int module;

class TestQueue : public EventQueue {
public:
    std::deque<Message> pending;
    bool isEmpty() final { return pending.empty(); }
    void clear() final { pending.clear(); }
    void execute() final { while (!isEmpty()) assert(step() == CG_SUCCESS); }
    cg_status step() {
        assert(!pending.empty());
        auto message = std::move(pending.front());
        pending.pop_front();
        const auto target = std::get<LocalDestination>(message.destination);
        return target.dst->processEvent(target.dstPort, std::move(message.event));
    }

protected:
    bool push(Message&& message) final {
        assert(pending.size() < 4);
        pending.push_back(std::move(message));
        return true;
    }
};
}

osMemoryPoolId_t osMemoryPoolNew(uint32_t count, uint32_t bytes, const osMemoryPoolAttr_t* attributes)
{
    assert(poolsCreated < pools.size() && count <= 3 && attributes->mp_size >= count * bytes);
    auto& result = pools[poolsCreated++];
    result = {static_cast<std::byte*>(attributes->mp_mem), count, bytes, 0};
    return &result;
}
uint32_t osMemoryPoolGetBlockSize(osMemoryPoolId_t id) { return static_cast<TestPool*>(id)->bytes; }

void* osMemoryPoolAlloc(osMemoryPoolId_t id, uint32_t timeout)
{
    assert(timeout == 0);
    auto& p = *static_cast<TestPool*>(id);
    for (uint32_t index = 0; index < p.count; ++index) {
        if (p.used & (1U << index)) continue;
        p.used |= 1U << index;
        return p.storage + index * p.bytes;
    }
    return nullptr;
}

int osMemoryPoolFree(osMemoryPoolId_t id, void* block)
{
    auto& p = *static_cast<TestPool*>(id);
    const auto offset = static_cast<std::byte*>(block) - p.storage;
    assert(offset >= 0 && offset % p.bytes == 0 && uint32_t(offset) < p.count * p.bytes);
    const auto mask = 1U << (offset / p.bytes);
    assert(p.used & mask);
    p.used &= ~mask;
    return 0;
}

extern "C" int camera_init(void)
{
    assert(!cameraInitialized);
    cameraInitialized = true;
    return 0;
}
extern "C" void camera_uninit(void)
{
    assert(cameraInitialized);
    cameraInitialized = false;
}
extern "C" void record_camera_capture_stats(void)
{
    stats.captured = camera.progress().frames;
    stats.frame_started = camera.progress().started;
}
extern "C" int camera_capture(uint16_t* pixels, uint32_t)
{
    assert(cameraInitialized && captures == presents);
    assert(reinterpret_cast<uintptr_t>(pixels) % 32 == 0);
    if (captureError) return captureError;
    ++captures;
    ++camera_frames;
    test_tick += 20;
    std::fill_n(pixels, BOARD_CAMERA_WIDTH * BOARD_CAMERA_HEIGHT, uint16_t(0x07e0));
    return 0;
}
extern "C" int detection_forward(void* model, const int8_t* input, int8_t* h0, int8_t* h1, uint32_t* ticks)
{
    assert(model == &module && input[0] == 21);
    if (inferenceError) return inferenceError;
    std::fill_n(h0, FaceInference::head0Bytes, int8_t(-128));
    std::fill_n(h1, FaceInference::head1Bytes, int8_t(-128));
    *ticks = 3000;
    test_tick += 3;
    return 0;
}
extern "C" int lcd_present(uint16_t* buffer)
{
    assert(captures == presents + 1 && buffer != previousLcd);
    if (displayError) return displayError;
    previousLcd = buffer;
    ++presents;
    test_tick += presentMs;
    return 0;
}

int main()
{
    alignas(32) static std::byte raw[CameraCaptureSession::storageBytes(BOARD_CAMERA_BYTES)];
    static uint16_t lcd0[LCD_PIXELS], lcd1[LCD_PIXELS];
    static stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) + 192 * 192 * 3> rgbStorage;
    static stream_buffer::PoolStorage<1, sizeof(buffer::ImageMetadata) + 192 * 192> grayStorage;
    static stream_buffer::PoolStorage<1, FaceInference::head0Bytes + FaceInference::head1Bytes> headStorage;
    static stream_buffer::PoolStorage<3, FACE_MAX_CANDIDATES * sizeof(ScoredBox)> boxStorage;
    auto rgb = rgbStorage.init("RGB");
    auto gray = grayStorage.init("gray");
    auto heads = headStorage.init("heads");
    auto boxes = boxStorage.init("boxes");

    assert(camera.init(raw, sizeof(raw), 500, 1000) == -412 && !cameraInitialized);
    assert(camera.init(raw, sizeof(raw), 2000) == 0);
    HardwareParams hardware{&module, &camera, {lcd0, lcd1}, &stats};

    TestQueue queue;
    ImageFrameClock clock(&queue);
    CameraCapture source(&queue, {&hardware});
    Rgb565CenterCrop crop(&queue, {192, 192, 0, rgb});
    Rgb888ToGrayInt8 convert(&queue, {gray});
    FaceInference inference(&queue, {&hardware, heads});
    FaceDecode decode(&queue, {&hardware, boxes});
    NonMaximumSuppression nms(&queue, {FACE_MAX_CANDIDATES, .45f, boxes});
    FaceDisplay display(&queue, {&hardware, 200});
    clock.subscribe(0, source, 0);
    source.subscribe(0, crop, 0);
    crop.subscribe(0, convert, 0);
    crop.subscribe(0, display, 0);
    convert.subscribe(0, inference, 0);
    inference.subscribe(0, decode, 0);
    decode.subscribe(0, nms, 0);
    nms.subscribe(0, display, 1);
    display.subscribe(0, clock, 0);
    for (auto* node : std::array<StreamNode*, 7>{&source, &crop, &convert, &inference, &decode, &nms, &display})
        assert(node->init() == CG_SUCCESS);

    assert(clock.resume() == CG_SUCCESS);
    while (presents < 100) assert(queue.step() == CG_SUCCESS);
    assert(test_tick == 20000 && stats.captured == 100 && stats.frames_presented == 100);
    assert(stats.cropped == 100 && stats.grayscaled == 100 && stats.preprocessed == 100 &&
           stats.inferences == 100 && stats.decoded == 100 && stats.nms == 100);
    assert(stats.frame_deadline_misses == 0 && stats.frame_ticks_max == 73000);
    for (const auto& p : pools) assert(!p.used);  // The next request can reuse every pool.

    captureError = -99;
    assert(queue.step() == CG_SUCCESS && queue.step() == -99);
    assert(stats.captured == 100);
    captureError = 0;
    presentMs = 250;
    assert(clock.resume() == CG_SUCCESS);
    while (presents < 101) assert(queue.step() == CG_SUCCESS);
    assert(stats.frame_deadline_misses == 1);
    queue.clear();

    // Format and size are checked independently of ownership.
    auto wrong = stream_buffer::allocate(rgb, sizeof(buffer::ImageMetadata) + 6);
    assert(crop.processEvent(0, Event(kValue, kNormalPriority, uint32_t(IMAGE_FORMAT_RGB888), wrong)) ==
           CG_BUFFER_ERROR);
    assert(convert.processEvent(0, Event(kValue, kNormalPriority, uint32_t(IMAGE_FORMAT_RGB888), std::move(wrong))) ==
           CG_BUFFER_ERROR);
    assert(queue.isEmpty());

    // DMA remains borrowed until the last reference is destroyed.
    BufferPtr frame, blocked;
    assert(camera.acquire(frame) == 0);
    BufferPtr retained = frame;
    frame.reset();
    assert(camera.acquire(blocked) == CameraCaptureSession::ownership_error);
    retained.reset();
    ++presents;  // Allow the mock sensor to take another standalone snapshot.
    assert(camera.acquire(frame) == 0);
    frame.reset();
    camera.uninit();
    assert(camera.acquire(frame) == -811 && !cameraInitialized);
    std::puts("PASS: 101 event-driven frames, pooled buffers, image-format checks and DMA lease release");
}
