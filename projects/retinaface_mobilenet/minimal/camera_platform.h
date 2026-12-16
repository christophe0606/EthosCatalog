// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the DevKit-E8 camera, Ethos-U85 and single-thread timer. */
int minimal_camera_init(void);

/** Capture one VGA RGB565 frame into a 32-byte-aligned, DMA-visible buffer. */
int minimal_camera_capture(uint16_t *pixels);

#ifdef __cplusplus
}
#endif
