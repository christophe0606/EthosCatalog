// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

// LLD wraps the same board DMA staging implementation selected by armlink.
#define $Sub$$sdsioClientSend __wrap_sdsioClientSend
#define $Super$$sdsioClientSend __real_sdsioClientSend
#include "../../board/DevKit-E8/sds_usb_tx.c"
