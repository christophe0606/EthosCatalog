// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../common/stream/app_config.hpp"
#include "sds_nodes/SdsPictureEndpoint.hpp"

inline constexpr uint32_t retinaface_sds_timeout_seconds = 5;
extern SdsPictureSourceParams retinafaceReplayParams;
extern SdsPictureSinkParams retinafaceRecordParams;
