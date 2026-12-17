/* Copyright 2026 Arm Limited and/or its affiliates.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef OCRIA_MRAM_MODEL_REGION_H
#define OCRIA_MRAM_MODEL_REGION_H

/** Dedicated read-only model reservation after the HP firmware load region. */
#define OCRIA_MRAM_MODEL_BASE 0x80300000
#define OCRIA_MRAM_MODEL_LIMIT (APP_MRAM_USER_BASE + APP_MRAM_USER_SIZE)

#endif
