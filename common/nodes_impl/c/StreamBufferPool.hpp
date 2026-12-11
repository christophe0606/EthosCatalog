// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "StreamNode.hpp"
#include "cmsis_os2.h"

#include <cstring>

namespace stream_buffer {
using arm_cmsis_stream::BufferPtr;
using arm_cmsis_stream::RawBuffer;
using arm_cmsis_stream::UniquePtr;

/** @brief Read the payload under a shared lock without copying or retaining it. */
template<typename Read>
cg_status read(const BufferPtr& buffer, Read&& readPayload) {
    if (!buffer) return CG_BUFFER_ERROR;
    bool lockError = false;
    const auto status = buffer.lock_shared(lockError, [&](const RawBuffer& raw) {
        const auto* data = raw.buffer();
        return data ? readPayload(data, raw.buf_size) : CG_BUFFER_ERROR;
    });
    return lockError ? CG_OS_ERROR : status;
}

constexpr uint32_t blockBytes(uint32_t payloadBytes) {
    return (payloadBytes + 2 * sizeof(osMemoryPoolId_t) - 1) & ~(sizeof(osMemoryPoolId_t) - 1);
}

inline UniquePtr<std::byte> lease(osMemoryPoolId_t pool) {
    if (!pool) return {};
    auto* block = static_cast<std::byte*>(osMemoryPoolAlloc(pool, 0));
    if (!block) return {};
    std::memcpy(block, &pool, sizeof(pool));
    return UniquePtr<std::byte>(block + sizeof(pool), [](void* data) {
        auto* block = static_cast<std::byte*>(data) - sizeof(osMemoryPoolId_t);
        osMemoryPoolId_t owner;
        std::memcpy(&owner, block, sizeof(owner));
        osMemoryPoolFree(owner, block);
    });
}

inline BufferPtr allocate(osMemoryPoolId_t pool, uint32_t bytes) {
    if (!pool || bytes > UINT32_MAX - 2 * sizeof(osMemoryPoolId_t) ||
        osMemoryPoolGetBlockSize(pool) < blockBytes(bytes)) return {};
    auto storage = lease(pool);
    return storage ? BufferPtr::create_with(bytes, std::move(storage)) : BufferPtr{};
}

template<uint32_t Count, uint32_t PayloadBytes>
struct PoolStorage {
    alignas(32) std::byte storage[Count * blockBytes(PayloadBytes)];

    osMemoryPoolId_t init(const char* name) {
        osMemoryPoolAttr_t attributes{};
        attributes.name = name;
        attributes.mp_mem = storage;
        attributes.mp_size = sizeof(storage);
        return osMemoryPoolNew(Count, blockBytes(PayloadBytes), &attributes);
    }
};
}
