// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_sizes.h"
#include "../../common/stream/app_config.hpp"
#if RETINAFACE_GRAPH_USES_SDS
#include "retinaface_sds_config.hpp"
#endif

extern osMemoryPoolId_t retinafacePicturePool;
extern osMemoryPoolId_t retinafaceBoxPool;
