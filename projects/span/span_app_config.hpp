// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Use a unique filename so the generated scheduler finds SPAN's hooks.
#include "../../common/stream/app_config.hpp"
#include "sds_nodes/SdsPictureEndpoint.hpp"

// The generated free function deletes nodes. Clear their old addresses before
// allocating a fresh graph so that partial initialization can be rolled back.
#define CG_BEFORE_NODE_INIT nodes = {}

extern SdsPictureSourceParams spanReplayParams;
extern SdsEventSinkParams spanRecordParams;
