// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../common/stream/app_config.hpp"
#ifdef RETINAFACE_SDS
#include "retinaface_sds_config.hpp"
#endif

extern osMemoryPoolId_t retinafacePicturePool;
extern osMemoryPoolId_t retinafaceBoxPool;
