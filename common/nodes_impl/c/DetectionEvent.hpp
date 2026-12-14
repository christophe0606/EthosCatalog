// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "DetectionTypes.h"
#include "BufferEvent.hpp"

namespace detection {
template<typename Consume>
cg_status receiveBoxes(Event&& event, Consume consume) {
    if (event.event_id != kValue || !event.wellFormed<uint32_t, uint32_t, BufferPtr>()) return CG_BUFFER_ERROR;
    return event.apply<uint32_t, uint32_t, BufferPtr>(
        [&](uint32_t sequence, uint32_t count, BufferPtr boxes) {
            return buffer::readBuffer(boxes, [&](const std::byte* bytes, uint32_t size) {
                if (count > size / sizeof(ScoredBox) ||
                    reinterpret_cast<uintptr_t>(bytes) % alignof(ScoredBox)) return CG_BUFFER_ERROR;
                return consume(sequence, count, reinterpret_cast<const ScoredBox*>(bytes));
            });
        });
}
}
