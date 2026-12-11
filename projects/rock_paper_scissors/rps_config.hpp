// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../common/stream/app_config.hpp"
#include "sds_nodes/SdsPictureEndpoint.hpp"

extern SdsPictureSinkParams cameraRecorderParams;
extern osMemoryPoolId_t rpsRotatedCameraPool;
extern SdsPictureSourceParams rpsReplayParams;
extern SdsEventSinkParams rpsRecorderParams[3];
extern osMemoryPoolId_t rpsInputPool;
extern osMemoryPoolId_t rpsOutputPool;
