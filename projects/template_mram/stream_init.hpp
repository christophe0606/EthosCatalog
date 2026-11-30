// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "hardware_params.h"
// Run the graph on the CMSIS Stream threads until it stops or reports an error.
int stream_run_app(const HardwareParams& hardware);
