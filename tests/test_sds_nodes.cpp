// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "app_config.hpp"
#include "IdentifiedNode.hpp"
#include "Rgb565RotateClockwise.hpp"
#include "sds_nodes/SDSCamera.hpp"
#include "sds_nodes/SDSMicrophone.hpp"
#include "sds_nodes/SdsPictureSink.hpp"
#include "sds_nodes/SdsPicturePlaybackStop.hpp"
#include "sds_nodes/SdsPictureSource.hpp"
#include "sds_nodes/SdsRunService.hpp"
#include "sds_nodes/SdsSink.hpp"
#include "sds_nodes/SdsSource.hpp"
#include "scheduler_app.h"
#include "sdsio_client.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

struct Record {
    uint32_t timeslot;
    std::vector<uint8_t> payload;
};

struct TestStream {
    std::deque<Record> records;
    std::deque<int32_t> errors;
    std::vector<uint32_t> attemptedTimeslots;
    std::vector<uint32_t> writeTicks;
    unsigned readCalls = 0;
    void* readBuffer = nullptr;
    const void* writeBuffer = nullptr;

    template<typename Sample, size_t samples>
    void add(uint32_t timeslot, const std::array<Sample, samples>& values) {
        auto bytes = reinterpret_cast<const uint8_t*>(values.data());
        records.push_back({timeslot, {bytes, bytes + sizeof(Sample) * samples}});
    }
};

static std::vector<sdsId_t> closeOrder;
static sdsId_t closeFailure;
static sdsId_t openFailure;
static std::deque<int32_t> initResults;
static std::deque<uint32_t> hostFlags;
static int32_t exchangeResult = SDS_OK;
static unsigned transportStops, clientStops;

extern "C" {
volatile uint32_t sdsState = SDS_STATE_INACTIVE;
volatile uint32_t sdsFlags;

int32_t sdsInit(sdsEvent_t) {
    assert(!initResults.empty());
    const auto result = initResults.front();
    initResults.pop_front();
    return result;
}

int32_t sdsUninit() { ++transportStops; return SDS_OK; }
int32_t sdsioClientUninit() { ++clientStops; return SDS_OK; }

int32_t sdsExchange() {
    assert(!hostFlags.empty());
    sdsFlags = hostFlags.front();
    hostFlags.pop_front();
    return exchangeResult;
}

void sdsFlagsModify(uint32_t set, uint32_t clear) {
    sdsFlags = (sdsFlags | set) & ~clear;
}
}

extern "C" sdsId_t sdsOpen(const char*, sdsMode_t, void* buffer, uint32_t) {
    if (buffer == openFailure) {
        openFailure = nullptr;
        return nullptr;
    }
    return buffer;
}

extern "C" int32_t sdsClose(sdsId_t id) {
    closeOrder.push_back(id);
    if (closeFailure != id) return SDS_OK;
    closeFailure = nullptr;
    return SDS_ERROR_TIMEOUT;
}

extern "C" int32_t sdsRead(sdsId_t id, uint32_t* timeslot, void* buffer, uint32_t size) {
    auto& stream = *static_cast<TestStream*>(id);
    ++stream.readCalls;
    if (!stream.errors.empty()) {
        auto result = stream.errors.front();
        stream.errors.pop_front();
        return result;
    }
    if (stream.records.empty()) return SDS_EOS;
    const auto& record = stream.records.front();
    if (record.payload.size() > size) return SDS_ERROR_PARAMETER;
    const auto bytes = static_cast<int32_t>(record.payload.size());
    stream.readBuffer = buffer;
    std::memcpy(buffer, record.payload.data(), bytes);
    *timeslot = record.timeslot;
    stream.records.pop_front();
    return bytes;
}

extern "C" int32_t sdsWrite(sdsId_t id, uint32_t timeslot, const void* buffer, uint32_t size) {
    auto& stream = *static_cast<TestStream*>(id);
    stream.attemptedTimeslots.push_back(timeslot);
    stream.writeTicks.push_back(osKernelGetTickCount());
    if (!stream.errors.empty()) {
        auto result = stream.errors.front();
        stream.errors.pop_front();
        return result;
    }
    auto bytes = static_cast<const uint8_t*>(buffer);
    stream.writeBuffer = buffer;
    stream.records.push_back({timeslot, {bytes, bytes + size}});
    return static_cast<int32_t>(size);
}


std::pmr::synchronized_pool_resource pool;
void* EventQueue::handlerData = nullptr;
EventQueue::AppHandler EventQueue::handler = nullptr;
std::atomic<bool> EventQueue::handlerReady_ = false;

constexpr uint32_t pictureBytes = 8;
struct TestPicturePool {
    alignas(void*) std::byte blocks[2][sdsPicturePoolBlockBytes(16, IMAGE_FORMAT_RGB565)];
    unsigned capacity = 1;
    unsigned inUse = 0;
    bool allocated[2]{};
};

static HardwareParams sdsHardware(SdsSession& session) {
    HardwareParams result{};
    result.sds = &session;
    return result;
}

uint32_t osMemoryPoolGetBlockSize(osMemoryPoolId_t) { return sizeof(TestPicturePool::blocks[0]); }
uint32_t osMemoryPoolGetCapacity(osMemoryPoolId_t pool) {
    return static_cast<TestPicturePool*>(pool)->capacity;
}

void* osMemoryPoolAlloc(osMemoryPoolId_t id, uint32_t timeout) {
    assert(timeout == 0);
    auto& pool = *static_cast<TestPicturePool*>(id);
    for (unsigned slot = 0; slot < pool.capacity; ++slot) {
        if (pool.allocated[slot]) continue;
        pool.allocated[slot] = true;
        ++pool.inUse;
        return pool.blocks[slot];
    }
    return nullptr;
}

osStatus_t osMemoryPoolFree(osMemoryPoolId_t id, void* block) {
    auto& pool = *static_cast<TestPicturePool*>(id);
    for (unsigned slot = 0; slot < pool.capacity; ++slot) {
        if (block != pool.blocks[slot]) continue;
        assert(pool.allocated[slot]);
        pool.allocated[slot] = false;
        --pool.inUse;
        return osOK;
    }
    assert(false);
    return osError;
}

class TestPictureQueue : public EventQueue {
public:
    bool isEmpty() final { return messages.empty(); }
    void clear() final { messages.clear(); }
    void execute() final {
        while (!isEmpty()) {
            auto message = std::move(messages.front());
            messages.pop_front();
            auto dst = std::get<LocalDestination>(message.destination);
            assert(dst.dst->processEvent(dst.dstPort, std::move(message.event)) == CG_SUCCESS);
        }
    }

    bool accepting = true;
    std::deque<Message> messages;

protected:
    bool push(Message&& message) final {
        if (!accepting) return false;
        messages.push_back(std::move(message));
        return true;
    }
};

using PictureNotice = std::pair<uint32_t, int32_t>;
class PictureNotices : public StreamNode {
public:
    cg_status processEvent(int, Event&& event) final {
        assert(event.wellFormed<int32_t>());
        notices.emplace_back(event.event_id, event.get<int32_t>());
        return CG_SUCCESS;
    }
    std::vector<PictureNotice> notices;
};

static BufferPtr retainPicture(Event& event, uint32_t expectedTimeslot) {
    assert((event.wellFormed<uint32_t, BufferPtr>()));
    BufferPtr retained;
    auto copy = event.clone();
    assert((copy.apply<uint32_t, BufferPtr>([&](uint32_t timeslot, BufferPtr pixels) {
        assert(timeslot == expectedTimeslot && pixels);
        retained = std::move(pixels);
    }) == CG_SUCCESS));
    return retained;
}

static void exerciseClockwiseImageRotation() {
    TestPictureQueue queue;
    TestPicturePool inputPool, outputPool;
    PictureNotices destination;
    Rgb565RotateClockwise rotate(&queue, {&outputPool});
    assert(rotate.init() == CG_SUCCESS);
    rotate.subscribe(0, destination, 0);

    const buffer::ImageMetadata source{3, 2, 8, 9, 100, 200, 300, 0};
    const std::array<uint16_t, 8> pixels{1, 2, 3, 0xffff, 4, 5, 6, 0xffff};
    auto input = stream_buffer::allocate(&inputPool, sizeof(source) + sizeof(pixels));
    assert(buffer::writeBuffer(input, [&](std::byte* data, uint32_t) {
        std::memcpy(data, &source, sizeof(source));
        std::memcpy(data + sizeof(source), pixels.data(), sizeof(pixels));
        return CG_SUCCESS;
    }) == CG_SUCCESS);
    assert(rotate.processEvent(0, Event(kValue, kNormalPriority,
        static_cast<uint32_t>(IMAGE_FORMAT_RGB565), std::move(input))) == CG_SUCCESS);
    assert(!inputPool.inUse && outputPool.inUse == 1 && queue.messages.size() == 1);

    const std::array<uint16_t, 6> expected{4, 1, 5, 2, 6, 3};
    assert(buffer::receiveImage(std::move(queue.messages.front().event), IMAGE_FORMAT_RGB565, [&](BufferPtr result) {
        return buffer::readImage(result, IMAGE_FORMAT_RGB565, [&](const buffer::ImageMetadata& meta, const std::byte* data) {
            assert(meta.width == 2 && meta.height == 3 && meta.stride == 4);
            assert(meta.sequence == source.sequence && meta.timeslot == source.timeslot);
            assert(meta.started == source.started && meta.captureTick == source.captureTick);
            assert(std::memcmp(data, expected.data(), sizeof(expected)) == 0);
            return CG_SUCCESS;
        });
    }) == CG_SUCCESS);
    queue.clear();
    assert(!outputPool.inUse);
}

static void exerciseScheduler() {
    AppParams params{};
    sdsFlags = SDS_FLAG_ALIVE | SDS_FLAG_START | SDS_FLAG_PLAYBACK;
    TestStream replay, capture;
    for (int16_t i = 0; i < 4; ++i) {
        replay.add(99 + 8 * i, std::array<int16_t, 2>{{static_cast<int16_t>(2 * i),
                                                      static_cast<int16_t>(2 * i + 1)}});
    }
    replay.errors = {SDS_NO_DATA, SDS_ERROR};
    capture.errors = {SDS_NO_SPACE};
    test_rtos::tick = 0;
    SdsPlaybackTiming timing;
    params.replay = {250, 2, &replay, &timing};
    params.record = {&capture, &timing};

    TestStream pictureReplay, pictureCapture;
    const std::array<uint16_t, 4> pixels{{1, 257, 42, 255}};
    pictureReplay.add(UINT32_MAX, pixels);
    pictureReplay.add(4, pixels);
    TestPicturePool picturePool;
    TestPictureQueue queue;
    params.picture_replay.stream = &pictureReplay;
    params.picture_replay.pool = &picturePool;
    params.picture_replay.pictureBytes = pictureBytes;
    params.picture_replay.playback.timeoutTicks = 2;
    params.picture_record = {pictureBytes, 2, &pictureCapture};
    assert(init_scheduler_app(&queue, &params) == CG_SUCCESS);
    int error = CG_SUCCESS;
    assert(scheduler_app(&error) == 2);
    assert(error == CG_STOP_SCHEDULER && timing.timeslot == 123);

    auto& source = *static_cast<SdsPictureSource*>(get_scheduler_app_node(STREAM_APP_PICTURE_REPLAY_ID)->obj);
    auto& sink = *static_cast<SdsEventSink*>(get_scheduler_app_node(STREAM_APP_PICTURE_RECORD_ID)->obj);
    const auto request = [&] { return source.processEvent(0, Event(kDo, kNormalPriority)); };
    pictureReplay.errors = {SDS_NO_DATA, SDS_ERROR};
    assert(request() == CG_SUCCESS && queue.messages.size() == 1 && picturePool.inUse);
    assert(request() == CG_MEMORY_ALLOCATION_FAILURE && pictureReplay.records.size() == 1);
    auto retained = retainPicture(queue.messages.front().event, UINT32_MAX);
    pictureCapture.errors = {SDS_NO_SPACE};
    queue.execute();
    assert(picturePool.inUse && pictureCapture.records.size() == 1);
    assert(pictureCapture.writeBuffer == pictureReplay.readBuffer);
    assert(pictureCapture.records.front().timeslot == UINT32_MAX);
    assert(std::memcmp(pictureCapture.records.front().payload.data(), pixels.data(), pictureBytes) == 0);
    retained.reset();
    assert(!picturePool.inUse);

    assert(request() == CG_SUCCESS && picturePool.inUse);
    queue.clear();
    assert(!picturePool.inUse);

    PictureNotices notices;
    source.subscribe(1, notices, 0);
    assert(request() == CG_SUCCESS && source.lastSdsStatus() == SDS_EOS && !picturePool.inUse);
    assert(queue.messages.front().event.event_id ==
           SdsPictureSource::selectors[SdsPictureSource::pictureEnd]);
    queue.clear();

    pictureReplay.errors = {SDS_NO_DATA, SDS_NO_DATA, SDS_NO_DATA};
    assert(request() == CG_BUFFER_UNDERFLOW && queue.isEmpty() && !picturePool.inUse);
    pictureReplay.add(5, std::array<uint16_t, 1>{{1}});
    assert(request() == CG_BUFFER_ERROR && queue.isEmpty() && !picturePool.inUse);
    pictureReplay.add(6, pixels);
    queue.accepting = false;
    assert(request() == CG_EVENT_QUEUE_FULL && queue.isEmpty() && !picturePool.inUse);
    queue.accepting = true;

    pictureReplay.add(7, pixels);
    assert(request() == CG_SUCCESS);
    retained = retainPicture(queue.messages.front().event, 7);
    SdsEventSink wrongSize(SdsEventSinkDirectSettings{pictureBytes - 1, 0, &pictureCapture});
    assert(wrongSize.processEvent(0, queue.messages.front().event.clone()) == CG_BUFFER_ERROR);
    pictureCapture.errors = {SDS_NO_SPACE, SDS_NO_SPACE, SDS_NO_SPACE};
    assert(sink.processEvent(0, queue.messages.front().event.clone()) == CG_BUFFER_OVERFLOW);
    assert(pictureCapture.records.size() == 1 && picturePool.inUse);
    queue.clear();
    free_scheduler_app();
    assert(picturePool.inUse);
    retained.reset();
    assert(!picturePool.inUse);

    assert(replay.readCalls == 7);
    assert((capture.attemptedTimeslots == std::vector<uint32_t>{107, 107, 123}));
    assert((capture.writeTicks == std::vector<uint32_t>{10, 11, 26}));
    assert(capture.records.size() == 2);
    for (size_t i = 0; i < capture.records.size(); ++i) {
        assert(capture.records[i].timeslot == 107 + 16 * i);
        std::array<int16_t, 4> samples;
        assert(capture.records[i].payload.size() == sizeof(samples));
        std::memcpy(samples.data(), capture.records[i].payload.data(), sizeof(samples));
        for (size_t j = 0; j < samples.size(); ++j) {
            assert(samples[j] == static_cast<int16_t>(4 * i + j));
        }
    }
}

static void exercisePictureOverflow() {
    TestStream replay;
    TestPicturePool imagePool;
    imagePool.capacity = 2;
    TestPictureQueue queue;
    PictureNotices graphNotices;
    PictureNotices appNotices;
    EventQueue::setHandler(&appNotices, [](int id, void* data, Event&& event) {
        assert(id == 13);
        return static_cast<PictureNotices*>(data)->processEvent(0, std::move(event)) == CG_SUCCESS;
    });

    const std::array<uint16_t, 4> pixels{{1, 2, 3, 4}};
    for (uint32_t slot : {UINT32_MAX - 15, 17U, 51U, 120U, 153U, 186U, 219U, 218U}) {
        replay.add(slot, pixels);
    }
    {
        SdsPictureSourceDirectSettings params{};
        params.stream = &replay;
        params.pool = &imagePool;
        params.pictureBytes = pictureBytes;
        params.playback.framesPerSecond = 30;
        params.overflowPolicy = static_cast<uint32_t>(SdsPictureOverflowPolicy::Skip);
        SdsPictureSource source(&queue, params);
        source.setID(13);
        source.subscribe(0, graphNotices, 0);
        source.subscribe(1, graphNotices, 0);
        assert(source.init() == CG_SUCCESS && imagePool.inUse == 1);
        const auto request = [&] { return source.processEvent(0, Event(kDo, kNormalPriority)); };

        // Keep the first picture live. The request across timestamp wrap consumes one
        // frame into the reserved block when the output pool slot is already held.
        assert(request() == CG_SUCCESS && imagePool.inUse == 2);
        assert(request() == CG_SUCCESS && queue.messages.size() == 1 && replay.records.size() == 6);
        queue.clear();
        assert(request() == CG_SUCCESS && queue.messages.size() == 1);  // 34 ms
        queue.clear();
        assert(request() == CG_SUCCESS && queue.isEmpty());             // 69 ms gap
        assert(request() == CG_SUCCESS && queue.messages.size() == 1);  // resynchronized
        queue.clear();

        queue.accepting = false;
        assert(request() == CG_SUCCESS && queue.isEmpty() && imagePool.inUse == 1);
        queue.accepting = true;
        assert(request() == CG_SUCCESS && queue.messages.size() == 1);
        queue.clear();
        assert(request() == CG_BUFFER_ERROR && queue.isEmpty());        // backward timestamp
    }
    assert(imagePool.inUse == 0);
    const auto dropped = SdsPictureSource::selectors[SdsPictureSource::pictureDropped];
    const auto error = SdsPictureSource::selectors[SdsPictureSource::pictureError];
    assert((graphNotices.notices == std::vector<PictureNotice>{
        {dropped, CG_MEMORY_ALLOCATION_FAILURE}, {dropped, CG_BUFFER_OVERFLOW},
        {dropped, CG_EVENT_QUEUE_FULL}, {error, CG_BUFFER_ERROR}}));
    assert(appNotices.notices == graphNotices.notices);

    replay.add(0, pixels);
    replay.add(41, pixels);
    SdsPictureSourceDirectSettings params{};
    params.stream = &replay;
    params.pool = &imagePool;
    params.pictureBytes = pictureBytes;
    params.playback.framesPerSecond = 25;
    SdsPictureSource source(&queue, params);
    source.setID(13);
    source.subscribe(1, graphNotices, 0);
    assert(source.init() == CG_SUCCESS);
    assert(source.processEvent(0, Event(kDo, kNormalPriority)) == CG_SUCCESS);
    assert(source.processEvent(0, Event(kDo, kNormalPriority)) == CG_BUFFER_OVERFLOW);
    assert(graphNotices.notices.back() == PictureNotice(error, CG_BUFFER_OVERFLOW));
    assert(appNotices.notices == graphNotices.notices);
    EventQueue::setHandler(nullptr, nullptr);
}

static void exercisePictureReplayLifecycle() {
    TestStream first, second;
    TestPicturePool pool;
    TestPictureQueue queue;
    PictureNotices notices;
    const std::array<uint16_t, 4> pixels{{1, 2, 3, 4}};
    first.add(100, pixels);
    second.add(0, pixels);
    sdsId_t handle = &first;
    SdsPictureSourceDirectSettings params{};
    params.pool = &pool;
    params.pictureBytes = pictureBytes;
    params.streamHandle = &handle;
    params.statusHandlesErrors = 1;
    SdsPictureSource source(&queue, params);
    source.subscribe(0, notices, 0);
    source.subscribe(1, notices, 0);
    const auto request = [&] { return source.processEvent(0, Event(kDo, kNormalPriority)); };

    assert(source.init() == CG_SUCCESS);
    assert(request() == CG_SUCCESS && first.readCalls == 1 && pool.inUse);
    retainPicture(queue.messages.front().event, 100).reset();
    queue.clear();
    assert(!pool.inUse);

    queue.pause();
    assert(request() == CG_SUCCESS && first.readCalls == 1 && queue.isEmpty());
    handle = &second;
    source.resetState();
    queue.resume();
    assert(request() == CG_SUCCESS && second.readCalls == 1 && pool.inUse);
    retainPicture(queue.messages.front().event, 0).reset();
    queue.clear();
    assert(!pool.inUse);

    second.errors = {SDS_NO_DATA};
    assert(request() == CG_SUCCESS && source.lastSdsStatus() == SDS_NO_DATA && !pool.inUse);
    assert(notices.notices.size() == 1);
    assert(notices.notices.front() == PictureNotice(
        SdsPictureSource::selectors[SdsPictureSource::pictureError], CG_BUFFER_UNDERFLOW));
}

static void exercisePictureRunState() {
    TestStream replay;
    SdsSession::Endpoint input{"Input", &replay, 1};
    StreamRunState run;
    SdsSession session(&input, nullptr, 0, run);
    TestPicturePool pool;
    TestPictureQueue queue;
    SdsPictureSourceSettings params{};
    auto hardware = sdsHardware(session);
    params.hw_ = &hardware;
    params.run_ = &run;
    params.pool = &pool;
    params.pictureBytes = pictureBytes;
    SdsPictureSource source(&queue, params);
    SdsPicturePlaybackStop stop({params.hw_, params.run_});
    source.subscribe(1, stop, 0);
    assert(session.open() == SDS_OK);
    assert(source.init() == CG_SUCCESS && stop.init() == CG_SUCCESS);
    const auto request = [&] { return source.processEvent(0, Event(kDo, kNormalPriority)); };

    run.stopRequested = true;
    assert(request() == CG_SUCCESS && replay.readCalls == 0 && queue.isEmpty());
    run.stopRequested = false;
    bool stopped = false;
    EventQueue::setHandler(&stopped, [](int, void* arg, Event&& event) {
        assert(event.event_id == kStopGraph);
        *static_cast<bool*>(arg) = true;
        return true;
    });
    assert(request() == CG_SUCCESS && replay.readCalls == 1 && source.lastSdsStatus() == SDS_EOS);
    queue.execute();
    assert(stopped && run.endOfInput);
    EventQueue::setHandler(nullptr, nullptr);
    assert(session.close() == SDS_OK);
}

static void exerciseRecordedPicturePacing() {
    TestStream replay;
    TestPicturePool pool;
    TestPictureQueue queue;
    PictureNotices notices;
    const std::array<uint8_t, 6> pixels{1, 2, 3, 4, 5, 6};
    SdsPictureSourceDirectSettings params{};
    params.stream = &replay;
    params.pool = &pool;
    params.pictureBytes = pixels.size();
    params.format = IMAGE_FORMAT_RGB888;
    params.width = 2;
    params.height = 1;
    params.playback.maxGapMs = 30;
    SdsPictureSource source(&queue, params);
    source.subscribe(0, notices, 0);
    assert(source.init() == CG_SUCCESS);

    const auto read = [&](uint32_t timeslot, uint32_t releaseTick) {
        const auto requestTick = test_rtos::tick;
        replay.add(timeslot, pixels);
        assert(source.processEvent(0, Event(kDo, kNormalPriority)) == CG_SUCCESS);
        assert(test_rtos::tick == releaseTick && queue.messages.size() == 1);
        assert(buffer::receiveImage(std::move(queue.messages.front().event), IMAGE_FORMAT_RGB888, [&](BufferPtr frame) {
            return buffer::readImage(frame, IMAGE_FORMAT_RGB888, [&](const buffer::ImageMetadata& meta, const std::byte* data) {
                assert(meta.timeslot == timeslot && meta.width == 2 && meta.height == 1 && meta.stride == 6);
                assert(meta.captureTick == requestTick && meta.started == requestTick);
                assert(std::memcmp(data, pixels.data(), pixels.size()) == 0);
                return CG_SUCCESS;
            });
        }) == CG_SUCCESS);
        queue.clear();
        assert(!pool.inUse);
    };

    test_rtos::tick = 100;
    read(UINT32_MAX - 3, 100);
    read(4, 108);      // A small interval can cross the timeslot wrap.
    read(4, 108);      // Duplicates keep their recorded timeslot without adding a delay.
    read(200, 138);    // Longer gaps reach the cap.
    read(10, 168);     // A backward restart follows the same cap.
    source.resetState();
    read(2, 168);      // The first record of a fresh pattern releases immediately.

    test_rtos::tickFrequency = 128;
    assert(source.init() == CG_SUCCESS);
    test_rtos::tick = UINT32_MAX - 1;
    read(0, UINT32_MAX - 1);
    read(25, 2);       // 25 ms rounds up to four ticks across the RTOS tick wrap.
    test_rtos::tickFrequency = 1000;
}

static void exercisePictureClockCancellation() {
    const SdsPictureReplayTiming timing{0, 0, 30};
    sds_timing::PictureReplayClock clock(timing);
    assert(clock.valid());

    test_rtos::tick = 100;
    assert(clock.accept(0, false, [] { return false; }) == CG_SUCCESS);
    const auto stopping = [] { return test_rtos::tick >= 110; };
    assert(clock.accept(30, false, stopping) == CG_STOP_SCHEDULER);
    assert(test_rtos::tick == 110);

    // Cancelling a release leaves the previous successful timestamp and tick.
    assert(clock.accept(12, false, [] { return false; }) == CG_SUCCESS);
    assert(test_rtos::tick == 112);
}

static void exerciseSource() {
    TestStream replay;
    float storage[4]{};
    FIFO<float, 4, 0, 1> output(storage);
    SdsPlaybackTiming timing;
    SdsSource<float, 2> source(output, SdsSourceDirectSettings{{250, 2}, &replay, &timing});
    SdsSource<float, 2> unopened(output, SdsSourceDirectSettings{});
    SdsSource<float, 2> fractionalPeriod(output, SdsSourceDirectSettings{{249, 2}, &replay, &timing});
    assert(unopened.init() == CG_INIT_FAILURE && fractionalPeriod.init() == CG_INIT_FAILURE);
    assert(source.init() == CG_SUCCESS);

    test_rtos::tick = 0;
    sdsFlags = SDS_FLAG_ALIVE | SDS_FLAG_START;
    assert(source.run() == CG_BUFFER_ERROR);
    assert(replay.readCalls == 0 && output.nbSamplesInFIFO() == 0 && !timing.started);
    sdsFlags |= SDS_FLAG_PLAYBACK;
    replay.errors.assign(12, SDS_NO_DATA);
    assert(source.run() == CG_BUFFER_UNDERFLOW && source.lastSdsStatus() == SDS_NO_DATA);
    assert(test_rtos::tick == 8 && replay.readCalls == 9);
    assert(output.nbSamplesInFIFO() == 0 && !timing.started);
    replay.errors = {SDS_ERROR_IO};
    assert(source.run() == CG_BUFFER_ERROR && source.lastSdsStatus() == SDS_ERROR_IO);
    replay.add(13, std::array<float, 1>{{0.5f}});
    assert(source.run() == CG_BUFFER_ERROR && source.lastSdsStatus() == sizeof(float));
    assert(output.nbSamplesInFIFO() == 0 && !timing.started);

    test_rtos::tick = UINT32_MAX - 3;
    replay.add(14, std::array<float, 2>{{0.25f, -0.5f}});
    assert(source.run() == CG_SUCCESS && timing.timeslot == 14);
    assert(timing.nextReleaseTick == 4 && output.nbSamplesInFIFO() == 2);
    assert(output.getReadBuffer(1)[0] == 0.25f);
    replay.add(22, std::array<float, 2>{{0.75f, -1.0f}});
    assert(source.run() == CG_SUCCESS && timing.timeslot == 22);
    assert(test_rtos::tick == 4 && timing.pacingTimerCounts == 8);
    auto samples = output.getReadBuffer(3);
    assert(samples[0] == -0.5f && samples[1] == 0.75f && samples[2] == -1.0f);
    assert(source.run() == CG_STOP_SCHEDULER && source.lastSdsStatus() == SDS_EOS);

    replay.add(23, std::array<float, 2>{{0.25f, -0.5f}});
    assert(source.run() == CG_BUFFER_ERROR && source.lastSdsStatus() == 2 * sizeof(float));
    replay.add(30, std::array<float, 3>{{0.75f, -1.0f, 2.0f}});
    assert(source.run() == CG_BUFFER_ERROR && source.lastSdsStatus() == SDS_ERROR_PARAMETER);
    replay.records.clear();
    replay.errors.assign(12, SDS_NO_DATA);
    test_rtos::tick = 10; // Two ticks remain after the previous hop used six.
    const auto callsBeforeDeadline = replay.readCalls;
    assert(source.run() == CG_BUFFER_UNDERFLOW && source.lastSdsStatus() == SDS_NO_DATA);
    assert(test_rtos::tick == 12 && replay.readCalls == callsBeforeDeadline + 3);
    assert(output.nbSamplesInFIFO() == 0 && timing.timeslot == 22);

    test_rtos::tick = 11;
    test_rtos::wakeLatency = 2;
    const auto callsBeforeLateWake = replay.readCalls;
    assert(source.run() == CG_BUFFER_UNDERFLOW);
    assert(replay.readCalls == callsBeforeLateWake + 1);
    test_rtos::wakeLatency = 0;
}

static void exerciseRecordedSource() {
    TestStream playback;
    SdsSession::Endpoint replay{"Read", &playback, 1};
    StreamRunState run;
    SdsSession session(&replay, nullptr, 0, run);
    int16_t storage[4]{};
    FIFO<int16_t, 4> output(storage);
    auto sessionHardware = sdsHardware(session);
    SdsSource<int16_t, 2> source(output, SdsSourceRecordedSettings{&sessionHardware, &run, {250, 2000, 500}});
    assert(source.init() == CG_SUCCESS && session.open() == SDS_OK);
    sdsFlags = SDS_FLAG_PLAYBACK;
    test_rtos::tick = 1000;
    const std::array<int16_t, 2> payload{12, 34};
    const std::array<uint32_t, 3> timeslots{50, 170, 5};
    const std::array<uint32_t, 3> releases{1000, 1120, 1370};
    const std::array<uint32_t, 3> waits{0, 120, 250};
    for (size_t i = 0; i < timeslots.size(); ++i) {
        playback.add(timeslots[i], payload);
        assert(source.run() == CG_SUCCESS && test_rtos::tick == releases[i]);
        assert(session.timing().timeslot == timeslots[i]);
        assert(session.timing().nextReleaseTick == releases[i] + 500);
        assert(session.timing().pacingTimerCounts == waits[i]);
        assert(std::equal(payload.begin(), payload.end(), output.getReadBuffer(2)));
    }
    run.stopRequested = true;
    playback.add(125, payload);
    assert(source.run() == CG_STOP_SCHEDULER && playback.records.size() == 1);
    run.stopRequested = false;
    sdsFlags = 0;
    assert(source.run() == CG_STOP_SCHEDULER && playback.records.size() == 1);
    assert(output.nbSamplesInFIFO() == 0 && session.close() == SDS_OK);
}

static void exerciseSink() {
    TestStream capture;
    uint16_t storage[4]{};
    FIFO<uint16_t, 4> input(storage);
    SdsPlaybackTiming timing{20, 28, 0, true};
    SdsSink<uint16_t, 2> sink(input, SdsSinkDirectSettings{&capture, &timing});
    SdsSink<uint16_t, 2> noClock(input, SdsSinkDirectSettings{&capture, nullptr});
    assert(noClock.init() == CG_INIT_FAILURE && sink.init() == CG_SUCCESS);
    const std::array<uint16_t, 2> data{{12, 34}};
    std::copy(data.begin(), data.end(), input.getWriteBuffer(2));
    test_rtos::tick = 26;
    capture.errors = {SDS_NO_SPACE, SDS_NO_SPACE, SDS_NO_SPACE, 1, SDS_ERROR_IO};
    assert(sink.run() == CG_BUFFER_OVERFLOW && sink.lastSdsStatus() == SDS_NO_SPACE);
    assert((capture.writeTicks == std::vector<uint32_t>{26, 27, 28}));
    assert((capture.attemptedTimeslots == std::vector<uint32_t>{20, 20, 20}));
    assert(sink.run() == CG_BUFFER_ERROR && sink.lastSdsStatus() == 1);
    assert(sink.run() == CG_BUFFER_ERROR && sink.lastSdsStatus() == SDS_ERROR_IO);
    assert(input.nbSamplesInFIFO() == 2 && capture.records.empty());
    assert(sink.run() == CG_SUCCESS && input.nbSamplesInFIFO() == 0);
    assert(capture.records.size() == 1 && capture.records.front().timeslot == 20);
    assert(std::memcmp(data.data(), capture.records.front().payload.data(), sizeof(data)) == 0);
    sink.setRecordingEnabled(false);
    std::copy(data.begin(), data.end(), input.getWriteBuffer(2));
    assert(sink.run() == CG_SUCCESS && sink.lastSdsStatus() == SDS_OK && input.nbSamplesInFIFO() == 0);
    assert(capture.records.size() == 1);
    sink.setRecordingEnabled(true);
    std::copy(data.begin(), data.end(), input.getWriteBuffer(2));
    assert(sink.run() == CG_SUCCESS && capture.records.size() == 2);
}

static void exerciseSharedSession() {
    closeOrder.clear();
    TestStream playback, captureA, captureB;
    SdsSession::Endpoint replay{"Read", &playback, 1};
    SdsSession::Endpoint recorders[]{{"First", &captureA, 1}, {"Second", &captureB, 1}};
    StreamRunState run;
    SdsSession session(&replay, recorders, 2, run);
    int16_t sourceStorage[4]{}, sinkStorage[4]{};
    FIFO<int16_t, 4> sourceFifo(sourceStorage), sinkFifo(sinkStorage);
    auto hardware = sdsHardware(session);
    SdsSource<int16_t, 2> source(sourceFifo, SdsSourceSettings{&hardware, &run, {250, 2}});
    SdsSink<int16_t, 2> sinkA(sourceFifo, SdsSinkSettings{&hardware, &run, 0, 0});
    SdsSink<int16_t, 2> sinkB(sinkFifo, SdsSinkSettings{&hardware, &run, 1, 0});
    assert(source.init() == CG_SUCCESS && sinkA.init() == CG_SUCCESS && sinkB.init() == CG_SUCCESS);
    assert(session.open() == SDS_OK);
    const std::array<int16_t, 2> data{12, 34};
    playback.add(24, data);
    sdsFlags = SDS_FLAG_ALIVE | SDS_FLAG_START;
    assert(source.run() == CG_BUFFER_ERROR && playback.readCalls == 0 && sourceFifo.nbSamplesInFIFO() == 0);
    sdsFlags |= SDS_FLAG_PLAYBACK;
    run.stopRequested = true;
    assert(source.run() == CG_STOP_SCHEDULER && playback.readCalls == 0);
    run.stopRequested = false;
    assert(source.run() == CG_SUCCESS);
    std::copy(data.begin(), data.end(), sinkFifo.getWriteBuffer(2));
    run.stopRequested = true;
    assert(sinkA.run() == CG_STOP_SCHEDULER && sourceFifo.nbSamplesInFIFO() == 2 &&
           captureA.attemptedTimeslots.empty());
    run.stopRequested = false;
    assert(sinkA.run() == CG_SUCCESS && sinkB.run() == CG_SUCCESS);
    assert(captureA.records.front().timeslot == 24 && captureB.records.front().timeslot == 24);
    assert(source.run() == CG_STOP_SCHEDULER && run.endOfInput && sourceFifo.nbSamplesInFIFO() == 0);
    closeFailure = &captureA;
    assert(session.close() == SDS_ERROR_TIMEOUT);
    assert(session.recorderStream(0) == &captureA && !session.recorderStream(1));
    assert(session.playbackStream() == &playback && session.open() == SDS_ERROR);
    assert(session.close() == SDS_OK);
    assert((closeOrder == std::vector<sdsId_t>{&captureA, &captureB, &captureA, &playback}));

    SdsSession recordOnly(nullptr, recorders, 1, run);
    auto recordOnlyHardware = sdsHardware(recordOnly);
    SdsSink<int16_t, 2> recorder(sinkFifo, SdsSinkSettings{&recordOnlyHardware, &run, 0, 8});
    assert(recorder.init() == CG_SUCCESS);
    const auto writesBeforeRecording = captureA.attemptedTimeslots.size();
    std::copy(data.begin(), data.end(), sinkFifo.getWriteBuffer(2));
    assert(recorder.run() == CG_SUCCESS && captureA.attemptedTimeslots.size() == writesBeforeRecording);
    assert(recordOnly.open() == SDS_OK);
    for (uint32_t timeslot : {0U, 8U}) {
        std::copy(data.begin(), data.end(), sinkFifo.getWriteBuffer(2));
        assert(recorder.run() == CG_SUCCESS && captureA.records.back().timeslot == timeslot);
    }
    captureA.errors = {SDS_NO_SPACE};
    std::copy(data.begin(), data.end(), sinkFifo.getWriteBuffer(2));
    assert(recorder.run() == CG_SUCCESS && recorder.lastSdsStatus() == SDS_NO_SPACE);
    std::copy(data.begin(), data.end(), sinkFifo.getWriteBuffer(2));
    assert(recorder.run() == CG_SUCCESS && captureA.records.back().timeslot == 24);
    assert(recordOnly.close() == SDS_OK && recordOnly.open() == SDS_OK);
    std::copy(data.begin(), data.end(), sinkFifo.getWriteBuffer(2));
    assert(recorder.run() == CG_SUCCESS && captureA.records.back().timeslot == 0);
    assert(recordOnly.close() == SDS_OK);
}

static void exerciseLivePictureSink() {
    TestStream output;
    TestPicturePool pool;
    StreamRunState run;
    constexpr uint32_t imageFlag = 1U << 5;
    SdsSession::Endpoint recorder{"Image", &output, 1, nullptr, imageFlag};
    SdsSession session(nullptr, &recorder, 1, run);
    auto sessionHardware = sdsHardware(session);
    SdsPictureSink sink(SdsPictureSinkSettings{&sessionHardware, pictureBytes, {0, 0}, IMAGE_FORMAT_RGB565, 0});
    assert(sink.init() == CG_SUCCESS);

    const std::array<uint16_t, 4> pixels{{0x1234, 1, 2, 3}};
    const auto send = [&](uint32_t captureTick) {
        constexpr uint32_t size = sizeof(buffer::ImageMetadata) + pictureBytes;
        auto frame = stream_buffer::allocate(&pool, size);
        assert(frame);
        const buffer::ImageMetadata metadata{2, 2, 4, 0, 0, 0, captureTick, 0};
        assert(buffer::writeBuffer(frame, [&](std::byte* data, uint32_t) {
            std::memcpy(data, &metadata, sizeof(metadata));
            std::memcpy(data + sizeof(metadata), pixels.data(), pictureBytes);
            return CG_SUCCESS;
        }) == CG_SUCCESS);
        assert(sink.processEvent(0, Event(kValue, kNormalPriority,
            static_cast<uint32_t>(IMAGE_FORMAT_RGB565), std::move(frame))) == CG_SUCCESS);
        assert(!pool.inUse);
    };

    send(50);
    assert(output.attemptedTimeslots.empty());
    assert(session.open() == SDS_OK);
    send(60);
    assert(output.attemptedTimeslots.empty() && !session.recorderStream(0));
    assert(session.open(imageFlag) == SDS_ERROR && session.close() == SDS_OK);
    assert(session.open(imageFlag) == SDS_OK);
    send(80);
    output.errors = {SDS_NO_SPACE};
    send(120);
    assert(sink.lastSdsStatus() == SDS_NO_SPACE);
    sink.setRecordingEnabled(false);
    send(150);
    assert(sink.lastSdsStatus() == SDS_OK && session.recorderStream(0) == &output);
    sink.setRecordingEnabled(true);
    send(170);
    assert(session.close() == SDS_OK);
    send(210);
    assert(session.open(imageFlag) == SDS_OK);
    send(250);
    assert(session.close() == SDS_OK);
    assert((output.attemptedTimeslots == std::vector<uint32_t>{0, 40, 90, 0}));
    assert(output.records.size() == 3 && output.records[1].timeslot == 90);
    assert(output.records[0].payload.size() == pictureBytes);
    assert(std::memcmp(output.records[0].payload.data(), pixels.data(), pictureBytes) == 0);
}

static void exerciseSourceTimeslotRecording() {
    TestStream capture, output;
    TestPicturePool pool;
    StreamRunState run;
    SdsSession::Endpoint endpoints[]{{"Camera", &capture, 1}, {"Result", &output, 1}};
    SdsSession session(nullptr, endpoints, 2, run);
    auto sessionHardware = sdsHardware(session);
    SdsPictureSink camera(SdsPictureSinkSettings{&sessionHardware, pictureBytes, {0, 1}, IMAGE_FORMAT_RGB565, 0});
    SdsEventSink result(SdsEventSinkSettings{&sessionHardware, pictureBytes, 0, 1});
    assert(camera.init() == CG_SUCCESS && result.init() == CG_SUCCESS);

    const auto send = [&](uint32_t timeslot, uint32_t captureTick) {
        auto frame = stream_buffer::allocate(&pool, sizeof(buffer::ImageMetadata) + pictureBytes);
        const buffer::ImageMetadata meta{2, 2, 4, 1, timeslot, 0, captureTick, 0};
        assert(buffer::writeBuffer(frame, [&](std::byte* data, uint32_t) {
            std::memcpy(data, &meta, sizeof(meta));
            std::memset(data + sizeof(meta), 1, pictureBytes);
            return CG_SUCCESS;
        }) == CG_SUCCESS);
        assert(camera.processEvent(0, Event(kValue, kNormalPriority,
            static_cast<uint32_t>(IMAGE_FORMAT_RGB565), std::move(frame))) == CG_SUCCESS);
        auto data = stream_buffer::allocate(&pool, pictureBytes);
        assert(buffer::writeBuffer(data, [](std::byte* bytes, uint32_t size) {
            std::memset(bytes, 1, size);
            return CG_SUCCESS;
        }) == CG_SUCCESS);
        assert(result.processEvent(0, Event(kValue, kNormalPriority, timeslot, std::move(data))) == CG_SUCCESS);
        assert(!pool.inUse);
    };

    send(1000, 250);
    assert(session.open() == SDS_OK);
    send(1200, 300);
    assert(session.close() == SDS_OK);
    send(1400, 350);
    assert(session.open() == SDS_OK);
    send(1600, 400);
    assert(session.close() == SDS_OK);
    assert((capture.attemptedTimeslots == std::vector<uint32_t>{1200, 1600}));
    assert(capture.attemptedTimeslots == output.attemptedTimeslots);
    assert(capture.records.back().payload == output.records.back().payload);
}

static void exercisePlaybackEventSink() {
    TestStream input, primary, extra;
    TestPicturePool pool;
    StreamRunState run;
    constexpr uint32_t extraFlag = 1U << 5;
    SdsSession::Endpoint playback{"Input", &input, 1};
    SdsSession::Endpoint recorders[]{{"Primary", &primary, 1}, {"Extra", &extra, 1, nullptr, extraFlag}};
    SdsSession session(&playback, recorders, 2, run);
    auto sessionHardware = sdsHardware(session);
    SdsEventSink sink(SdsEventSinkSettings{&sessionHardware, pictureBytes, 2, 1});
    assert(sink.init() == CG_SUCCESS);

    const std::array<uint8_t, pictureBytes> payload{1, 2, 3, 4, 5, 6, 7, 8};
    const auto send = [&](uint32_t timeslot) {
        auto block = stream_buffer::allocate(&pool, pictureBytes);
        assert(block);
        assert(buffer::writeBuffer(block, [&](std::byte* data, uint32_t) {
            std::memcpy(data, payload.data(), payload.size());
            return CG_SUCCESS;
        }) == CG_SUCCESS);
        const auto status = sink.processEvent(0, Event(kValue, kNormalPriority, timeslot, std::move(block)));
        assert(!pool.inUse);
        return status;
    };

    assert(session.open() == SDS_OK);
    assert(send(9) == CG_SUCCESS && extra.attemptedTimeslots.empty());
    assert(session.close() == SDS_OK && session.open(extraFlag) == SDS_OK);
    test_rtos::tick = 100;
    extra.errors = {SDS_NO_SPACE, SDS_ERROR};
    assert(send(10) == CG_SUCCESS && extra.records.back().timeslot == 10);
    assert((extra.writeTicks == std::vector<uint32_t>{100, 101, 102}));
    assert(std::equal(payload.begin(), payload.end(), extra.records.back().payload.begin()));
    extra.errors.assign(3, SDS_NO_SPACE);
    assert(send(3) == CG_BUFFER_OVERFLOW && sink.lastSdsStatus() == SDS_NO_SPACE);
    sink.setRecordingEnabled(false);
    assert(send(12) == CG_SUCCESS && sink.lastSdsStatus() == SDS_OK);
    sink.setRecordingEnabled(true);
    assert(send(4) == CG_SUCCESS && extra.records.back().timeslot == 4);
    assert((extra.attemptedTimeslots == std::vector<uint32_t>{10, 10, 10, 3, 3, 3, 4}));
    assert(primary.attemptedTimeslots.empty());
    assert(session.close() == SDS_OK);
}

class TestRunService : public SdsRunService {
public:
    using SdsRunService::SdsRunService;
    std::vector<uint32_t> observedFlags;
    unsigned resets = 0;
    unsigned starts = 0;
    int finalResult = CG_INIT_FAILURE;
    int closeStatus = SDS_ERROR;

private:
    void onHostFlags(uint32_t flags) override { observedFlags.push_back(flags); }
    void onResetRequested() override { ++resets; }
    void onRunStarted() override { ++starts; }
    void onRunFinished(int result, int close) override {
        finalResult = result;
        closeStatus = close;
    }
};

static void exerciseOptionalPlaybackRecorder() {
    TestStream playback, output, extra, liveOutput;
    constexpr uint32_t extraFlag = 1U << 5;
    constexpr uint32_t playing = SDS_FLAG_ALIVE | SDS_FLAG_START | SDS_FLAG_PLAYBACK;
    SdsSession::Endpoint replay{"Read", &playback, 1};
    SdsSession::Endpoint recorders[]{
        {"Record", &output, 1},
        {"Extra", &extra, 1, nullptr, extraFlag},
        {"Live", &liveOutput, 1, nullptr, 0, true}
    };
    StreamRunState run;
    TestRunService service(&replay, recorders, 3, {50, extraFlag, false, 250});
    initResults = {SDS_OK};
    assert(service.init(&run) == SDS_OK);
    auto& session = service.session();
    int16_t outputStorage[4]{}, extraStorage[4]{}, liveStorage[4]{};
    FIFO<int16_t, 4> outputFifo(outputStorage), extraFifo(extraStorage), liveFifo(liveStorage);
    auto hardware = sdsHardware(session);
    SdsSink<int16_t, 2> sink(outputFifo, SdsSinkSettings{&hardware, &run, 0, 0});
    SdsSink<int16_t, 2> extraSink(extraFifo, SdsSinkSettings{&hardware, &run, 1, 0});
    SdsSink<int16_t, 2> skippedSink(liveFifo, SdsSinkSettings{&hardware, &run, 2, 0});
    assert(sink.init() == CG_SUCCESS && extraSink.init() == CG_SUCCESS);
    assert(skippedSink.init() == CG_SUCCESS);

    for (const bool requested : {false, true, false}) {
        // The server can set or clear the playlist flag when playback input opens.
        const auto beforeOpen = requested ? playing : playing | extraFlag;
        const auto afterOpen = requested ? playing | extraFlag : playing;
        hostFlags = {beforeOpen, afterOpen};
        if (sdsState == SDS_STATE_STOP_DONE) hostFlags.push_front(SDS_FLAG_ALIVE);
        const auto started = test_rtos::tick;
        assert(service.prepareRun() == CG_SUCCESS && sdsState == SDS_STATE_ACTIVE);
        assert(test_rtos::tick - started >= 250);
        assert(recorders[0].stream == &output && recorders[1].stream == (requested ? &extra : nullptr));
        assert(!recorders[2].stream);
        hostFlags = {requested ? playing : playing | extraFlag};
        assert(service.poll() == CG_SUCCESS);
        session.timing() = {24, 0, 0, true};
        outputFifo.getWriteBuffer(2);
        extraFifo.getWriteBuffer(2);
        liveFifo.getWriteBuffer(2);
        assert(sink.run() == CG_SUCCESS && extraSink.run() == CG_SUCCESS);
        assert(skippedSink.run() == CG_SUCCESS && liveFifo.nbSamplesInFIFO() == 0);
        assert(outputFifo.nbSamplesInFIFO() == 0 && extraFifo.nbSamplesInFIFO() == 0);
        assert(service.finishRun(CG_SUCCESS) == CG_SUCCESS);
    }
    assert(output.records.size() == 3 && extra.records.size() == 1);
    assert(extra.records.front().timeslot == 24);
    service.uninit();

    assert(liveOutput.attemptedTimeslots.empty());
    SdsSession liveSession(nullptr, &recorders[2], 1, run);
    auto liveSessionHardware = sdsHardware(liveSession);
    SdsSink<int16_t, 2> liveSink(liveFifo, SdsSinkSettings{&liveSessionHardware, &run, 0, 8});
    assert(liveSink.init() == CG_SUCCESS && liveSession.open() == SDS_OK);
    assert(liveSession.recorderStream(0) == &liveOutput);
    liveFifo.getWriteBuffer(2);
    assert(liveSink.run() == CG_SUCCESS && liveFifo.nbSamplesInFIFO() == 0);
    assert((liveOutput.attemptedTimeslots == std::vector<uint32_t>{0}));
    assert(liveSession.close() == SDS_OK);
}

static void exerciseRunService() {
    TestStream playback, output;
    SdsSession::Endpoint replay{"Read", &playback, 1};
    SdsSession::Endpoint recorder{"Record", &output, 1};
    StreamRunState run;
    constexpr uint32_t recording = SDS_FLAG_ALIVE | SDS_FLAG_START;
    constexpr uint32_t playing = recording | SDS_FLAG_PLAYBACK;
    constexpr uint32_t metadata = 1;
    test_rtos::tick = 0;
    sdsState = SDS_STATE_INACTIVE;

    TestRunService replayService(&replay, &recorder, 1, {50, metadata, false});
    initResults = {SDS_ERROR_IO, SDS_OK};
    assert(replayService.init(nullptr) == SDS_ERROR_PARAMETER);
    assert(replayService.init(&run) == SDS_OK && clientStops == 1 && test_rtos::tick == 250);
    hostFlags = {recording, playing | SDS_FLAG_RESET, playing | metadata};
    assert(replayService.prepareRun() == CG_SUCCESS && sdsState == SDS_STATE_ACTIVE);
    assert(replayService.starts == 1 && replayService.resets == 1 && test_rtos::tick == 350);
    assert((replayService.observedFlags == std::vector<uint32_t>{recording, playing | SDS_FLAG_RESET,
                                                                 playing | metadata}));
    hostFlags = {playing, recording};
    assert(replayService.poll() == CG_SUCCESS && replayService.poll() == CG_STOP_SCHEDULER);
    hostFlags = {playing};
    exchangeResult = SDS_ERROR_IO;
    assert(replayService.poll() == CG_BUFFER_ERROR);
    exchangeResult = SDS_OK;
    closeOrder.clear();
    sdsFlags |= metadata;
    assert(replayService.finishRun(CG_STOP_SCHEDULER) == CG_SUCCESS);
    assert(sdsState == SDS_STATE_STOP_DONE && !(sdsFlags & (SDS_FLAG_START | metadata)));
    assert(replayService.finalResult == CG_SUCCESS && replayService.closeStatus == SDS_OK);
    assert((closeOrder == std::vector<sdsId_t>{&output, &playback}));
    hostFlags = {playing | SDS_FLAG_TERMINATE, SDS_FLAG_ALIVE};
    assert(replayService.prepareRun() == CG_STOP_SCHEDULER && hostFlags.empty());
    replayService.uninit();
    assert(transportStops == 1 && !replay.stream && !recorder.stream);

    TestRunService recordService(nullptr, &recorder, 1, {});
    initResults = {SDS_ERROR_IO, SDS_OK};
    assert(recordService.init(&run) == SDS_OK);
    assert(recordService.prepareRun() == CG_SUCCESS && recordService.starts == 0);
    assert(initResults.size() == 2 && hostFlags.empty());
    assert(recordService.poll() == CG_SUCCESS && initResults.size() == 1);
    openFailure = &output;
    hostFlags = {playing, recording, recording, SDS_FLAG_ALIVE, SDS_FLAG_ALIVE, recording, recording | SDS_FLAG_RESET};
    assert(recordService.poll() == CG_SUCCESS && !recorder.stream && !(sdsFlags & SDS_FLAG_START));
    assert(recordService.poll() == CG_SUCCESS && !recorder.stream && sdsState == SDS_STATE_STOP_DONE);
    assert(recordService.poll() == CG_SUCCESS && recorder.stream && sdsState == SDS_STATE_ACTIVE);
    assert(recordService.session().recordingWrite(0).stream == &output);
    closeFailure = &output;
    assert(recordService.poll() == CG_SUCCESS && recorder.stream && sdsState == SDS_STATE_STOP_REQ);
    assert(!recordService.session().recordingWrite(0).stream);
    assert(recordService.poll() == CG_SUCCESS && !recorder.stream && sdsState == SDS_STATE_STOP_DONE);
    assert(recordService.poll() == CG_SUCCESS && recorder.stream && sdsState == SDS_STATE_ACTIVE);
    assert(recordService.session().recordingSequence() == 2);
    assert(recordService.poll() == CG_SUCCESS && !recorder.stream && sdsState == SDS_STATE_STOP_DONE);
    assert(recordService.starts == 0 && recordService.resets == 0 && hostFlags.empty());
    assert(recordService.finishRun(CG_STOP_SCHEDULER) == CG_STOP_SCHEDULER);
    recordService.uninit();
    assert(!recorder.stream && transportStops == 2);
    assert(recordService.init(&run) == SDS_OK);
    recordService.uninit();
    assert(transportStops == 2);
}

static unsigned micStarts, micStops;
static int16_t nextMicSample;

static void exerciseSdsMicrophone() {
    TestStream input, playbackOutput, liveOutput;
    SdsSession::Endpoint playback{"Input", &input, 1};
    SdsSession::Endpoint outputs[]{
        {"Output", &playbackOutput, 1},
        {"Live", &liveOutput, 1, nullptr, 0, true}
    };
    StreamRunState run;
    SdsRunService service(&playback, outputs, 2, {50, 0, false, 0, true});
    initResults = {SDS_OK};
    assert(service.init(&run) == SDS_OK);
    auto& session = service.session();
    const MicrophoneInput microphone{
        [] { ++micStarts; nextMicSample = 1; return 0; },
        [](int16_t* out) {
            for (unsigned i = 0; i < 3; ++i) out[i] = nextMicSample++;
            return 0;
        },
        3,
        [] { ++micStops; }
    };
    int16_t storage[4]{};
    FIFO<int16_t, 4> fifo(storage);
    auto hardware = sdsHardware(session);
    hardware.microphone = microphone;
    SDSMicrophone<int16_t, 2> source(fifo, SDSMicrophoneSettings{&hardware, &run, 1000, {250, 2000, 500}});
    SdsSink<int16_t, 2> sink(fifo, SdsSinkSettings{&hardware, &run, 1, 0});
    constexpr uint32_t recording = SDS_FLAG_ALIVE | SDS_FLAG_START;
    constexpr uint32_t playing = recording | SDS_FLAG_PLAYBACK;
    sdsState = SDS_STATE_INACTIVE;
    hostFlags = {recording};
    assert(service.prepareRun() == CG_SUCCESS);
    assert(!session.playbackStream() && !session.playingBack());
    assert(source.init() == CG_SUCCESS && sink.init() == CG_SUCCESS);
    assert(source.resume() == CG_SUCCESS);
    assert(source.run() == CG_SUCCESS && sink.run() == CG_SUCCESS);
    assert(source.run() == CG_SUCCESS && sink.run() == CG_SUCCESS);
    assert((liveOutput.attemptedTimeslots == std::vector<uint32_t>{0, 2}));
    assert(input.readCalls == 0 && micStarts == 1);
    hostFlags = {recording, playing};
    assert(service.poll() == CG_SUCCESS && service.poll() == CG_STOP_SCHEDULER);
    assert(source.pause() == CG_SUCCESS && micStops == 1);
    assert(service.finishRun(CG_STOP_SCHEDULER) == CG_SUCCESS);

    input.add(37, std::array<int16_t, 2>{8, 9});
    hostFlags = {SDS_FLAG_ALIVE, playing};
    assert(service.prepareRun() == CG_SUCCESS && session.playingBack());
    assert(outputs[0].stream && !outputs[1].stream);
    assert(source.resume() == CG_SUCCESS && source.run() == CG_SUCCESS && sink.run() == CG_SUCCESS);
    assert(session.timing().timeslot == 37 && input.readCalls == 1 && micStarts == 1);
    assert(source.run() == CG_STOP_SCHEDULER && run.endOfInput);
    assert(source.pause() == CG_SUCCESS);
    assert(service.finishRun(CG_STOP_SCHEDULER) == CG_SUCCESS);

    hostFlags = {SDS_FLAG_ALIVE, recording};
    assert(service.prepareRun() == CG_SUCCESS && source.resume() == CG_SUCCESS);
    assert(source.run() == CG_SUCCESS && sink.run() == CG_SUCCESS);
    assert(micStarts == 2 && liveOutput.records.back().timeslot == 0);
    assert(liveOutput.records.back().payload == liveOutput.records.front().payload);
    assert(source.pause() == CG_SUCCESS && micStops == 2);
    assert(service.finishRun(CG_STOP_SCHEDULER) == CG_SUCCESS);
    service.uninit();
}

std::array<uint16_t, 4> SDSCamera::selectors{301, 302, 303, 304};
static TestPicturePool cameraPool;

int CameraCaptureSession::acquire(BufferPtr& frame) {
    const auto tick = osKernelGetTickCount();
    const buffer::ImageMetadata meta{2, 2, 4, 12, tick, 17, tick, 0};
    const std::array<uint16_t, 4> pixels{8, 9, 10, 11};
    frame = stream_buffer::allocate(&cameraPool, sizeof(meta) + sizeof(pixels));
    return buffer::writeBuffer(frame, [&](std::byte* data, uint32_t) {
        std::memcpy(data, &meta, sizeof(meta));
        std::memcpy(data + sizeof(meta), pixels.data(), sizeof(pixels));
        return CG_SUCCESS;
    });
}

static void exerciseSdsCamera() {
    TestStream input, output;
    SdsSession::Endpoint replay{"Input", &input, 1};
    SdsSession::Endpoint recorder{"Output", &output, 1};
    StreamRunState run;
    SdsSession session(&replay, &recorder, 1, run);
    TestPicturePool replayPool;
    TestPictureQueue queue;
    CameraCaptureSession camera;
    SDSCameraSettings picture{};
    auto hardware = sdsHardware(session);
    picture.hw_ = &hardware;
    picture.hw_->camera = &camera;
    picture.run_ = &run;
    picture.pool = &replayPool;
    picture.pictureBytes = pictureBytes;
    picture.playback.timeoutTicks = 2;
    picture.format = IMAGE_FORMAT_RGB565;
    picture.width = picture.height = 2;
    SDSCamera source(&queue, picture);
    SdsPictureSink sink(SdsPictureSinkSettings{picture.hw_, pictureBytes, {2, 1}, picture.format, 0});
    SdsPictureSink unconfiguredSink(SdsPictureSinkSettings{picture.hw_, pictureBytes, {2, 0}, 0, 0});
    assert(unconfiguredSink.init() == CG_INIT_FAILURE);
    assert(session.open(0, 0, true) == SDS_OK);
    assert(source.init() == CG_SUCCESS && sink.init() == CG_SUCCESS);
    source.subscribe(0, sink, 0);

    const auto request = [&](uint32_t tick) {
        test_rtos::tick = tick;
        assert(source.processEvent(0, Event(kDo, kNormalPriority)) == CG_SUCCESS);
        queue.execute();
        assert(!cameraPool.inUse && !replayPool.inUse);
    };

    request(100);
    request(170);
    assert((output.attemptedTimeslots == std::vector<uint32_t>{0, 70}));
    assert(session.close() == SDS_OK);

    input.add(310, std::array<uint16_t, 4>{1, 2, 3, 4});
    assert(session.open() == SDS_OK);
    source.resetState();
    request(200);
    assert(output.records.back().timeslot == 310 && output.records.back().payload[0] == 1);
    bool stopped = false;
    EventQueue::setHandler(&stopped, [](int, void* arg, Event&& event) {
        assert(event.event_id == kStopGraph);
        *static_cast<bool*>(arg) = true;
        return true;
    });
    request(210);
    assert(stopped && run.finishRequested.load());
    EventQueue::setHandler(nullptr, nullptr);
    assert(session.close() == SDS_OK && session.open(0, 0, true) == SDS_OK);
    source.resetState();
    request(400);
    assert(output.records.back().timeslot == 0 && output.records.back().payload[0] == 8);
    assert(session.close() == SDS_OK);
}

static void exerciseSdsEventSink() {
    TestStream output;
    SdsSession::Endpoint recorder{"Signal", &output, 1};
    StreamRunState run;
    SdsSession session(nullptr, &recorder, 1, run);
    auto sessionHardware = sdsHardware(session);
    SdsEventSink sink(SdsEventSinkSettings{&sessionHardware, 0, 0, 0});
    TestPicturePool bufferPool;
    const std::array<uint8_t, 5> bytes{0xde, 0xad, 0, 0xbe, 0xef};
    const auto send = [&](uint32_t selector, uint32_t timeslot, uint32_t size) {
        auto payload = stream_buffer::allocate(&bufferPool, size);
        assert(buffer::writeBuffer(payload, [&](std::byte* data, uint32_t) {
            std::memcpy(data, bytes.data(), size);
            return CG_SUCCESS;
        }) == CG_SUCCESS);
        assert(sink.processEvent(0, Event(selector, kNormalPriority, timeslot, std::move(payload))) == CG_SUCCESS);
        assert(!bufferPool.inUse);
    };
    assert(sink.init() == CG_SUCCESS);
    send(kValue, 17, 3);
    assert(output.records.empty());
    assert(session.open() == SDS_OK);
    send(kValue, 21, 5);
    send(SdsPictureSource::selectors[SdsPictureSource::picture], 34, 3);
    assert((output.attemptedTimeslots == std::vector<uint32_t>{21, 34}));
    assert((output.records[0].payload == std::vector<uint8_t>{0xde, 0xad, 0, 0xbe, 0xef}));
    assert((output.records[1].payload == std::vector<uint8_t>{0xde, 0xad, 0}));
    assert(sink.processEvent(0, Event(kValue, kNormalPriority, uint32_t{34})) == CG_BUFFER_ERROR);
    assert(session.close() == SDS_OK);
}

int main() {
    exerciseScheduler();
    exerciseClockwiseImageRotation();
    exercisePictureOverflow();
    exercisePictureReplayLifecycle();
    exercisePictureRunState();
    exerciseRecordedPicturePacing();
    exercisePictureClockCancellation();
    exerciseSource();
    exerciseSink();
    exerciseSharedSession();
    exerciseRecordedSource();
    exerciseLivePictureSink();
    exerciseRunService();
    exerciseOptionalPlaybackRecorder();
    exerciseSourceTimeslotRecording();
    exercisePlaybackEventSink();
    exerciseSdsMicrophone();
    exerciseSdsCamera();
    exerciseSdsEventSink();
    std::puts("SDS audio, picture, live input and host lifecycle tests passed");
}
