// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>

/** @brief Bind a board's mono PCM capture to CMSIS Stream. */
typedef struct {
    int (*start)(void);
    int (*read)(int16_t* samples);
    size_t blockSamples;
    /** Stop capture and discard queued hardware samples before the next start. */
    void (*stop)(void);
} MicrophoneInput;
