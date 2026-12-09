// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../common/stream/app_config.hpp"
#include "cmsis_os2.h"

extern osMemoryPoolId_t detectionRgbPool;
extern osMemoryPoolId_t detectionGrayPool;
extern osMemoryPoolId_t detectionHeadPool;
extern osMemoryPoolId_t detectionBoxPool;
