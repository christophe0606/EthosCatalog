// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hardware_params.h"

int span_stream_start(const HardwareParams& hardware);
bool span_stream_request_picture();
void span_stream_stop();
