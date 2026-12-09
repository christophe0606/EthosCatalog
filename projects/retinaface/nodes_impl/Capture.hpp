// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NodeSupport.hpp"
#include "board_nodes.h"
#include "StreamRunState.hpp"

#ifdef RETINAFACE_SDS
#include "SdsSession.hpp"
#endif

template <typename OUT, int count>
class Capture : public GenericSource<OUT, count> {
public:
    Capture(FIFOBase<OUT>& output, const CaptureParams& params)
        : GenericSource<OUT, count>(output), hardware_(params.hw_) {
        static_assert(count == 1);
    }

    int run() final {
        auto& stats = *hardware_.stats;
        uint32_t first_tick;
        uint32_t started;
        uint32_t timeslot = 0;
#ifdef RETINAFACE_SDS
        {
            first_tick = osKernelGetTickCount();
            started = osKernelGetSysTimerCount();
            auto& session = *hardware_.sds;
            const auto stream = session.playbackStream();
            if (!stream) return CG_BUFFER_ERROR;
            // Drain complete strips as the SDS ring fills. Each record fits in
            // one 8 KiB transfer and re-arms reads even after a partial refill.
            constexpr unsigned rows = 10;
            constexpr unsigned pixels = rows * RETINAFACE_EDGE;
            constexpr auto bytes = static_cast<int32_t>(pixels * sizeof(uint16_t));
            static_assert(RETINAFACE_EDGE % rows == 0 && bytes + 8 <= 8192);
            const uint32_t deadline = osKernelGetTickCount() + 5 * osKernelGetTickFreq();
            for (unsigned strip = 0; strip < RETINAFACE_EDGE / rows; ++strip) {
                uint32_t strip_timeslot;
                for (;;) {
                    if (hardware_.run->stopRequested.load()) return CG_STOP_SCHEDULER;
                    const int32_t status = sdsRead(stream, &strip_timeslot,
                        hardware_.source_pixels + strip * pixels, bytes);
                    stats.source_status = status;
                    if (status == bytes) break;
                    if (status == SDS_EOS) {
                        if (strip) return CG_BUFFER_ERROR;
                        session.endOfInput();
                        return CG_STOP_SCHEDULER;
                    }
                    const auto result = sds_node_detail::waitToRetry(
                        status, SDS_NO_DATA, CG_BUFFER_UNDERFLOW, deadline);
                    if (result != CG_SUCCESS) return result;
                }
                if (!strip) timeslot = strip_timeslot;
                if (strip_timeslot - timeslot != strip) return CG_BUFFER_ERROR;
            }
            if (stats.captured) {
                const uint32_t interval = timeslot - stats.last_timeslot;
                if (!interval || interval > INT32_MAX || interval % 100) return CG_BUFFER_ERROR;
                stats.dropped += interval / 100 - 1;
            }
            stats.last_timeslot = timeslot;
        }
#else
        {
            int result = stats.captured ? 0 : retinaface_camera_request();
            if (!result) result = retinaface_camera_take(&first_tick, &started);
            stats.source_status = result;
            if (result) return result;
        }
#endif
        if (!stats.captured) stats.first_capture_tick = first_tick;
        ++stats.captured;
        *this->getWriteBuffer() = {hardware_.source_pixels, started, timeslot};
        return CG_SUCCESS;
    }

private:
    HardwareParams hardware_;
};
