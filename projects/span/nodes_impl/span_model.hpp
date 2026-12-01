// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

namespace span {
int model_init(void **module);
int run_tile(void *module, const float *input, const float **result);
int startup_check(void *module, const float **result);
}
