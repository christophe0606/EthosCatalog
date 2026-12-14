// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_params.h"
#include "sds_nodes/SdsPictureEndpoint.hpp"

/** @brief Settings for the standalone rotation node used by the SDS host test. */
struct Rgb565RotateClockwiseParams {
    void *pool;
};

#if defined(_MSC_VER)
#define __PRETTY_FUNCTION__ __FUNCSIG__
#endif

#define CG_BEFORE_BUFFER alignas(16)
