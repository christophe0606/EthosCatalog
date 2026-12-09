// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

// LLD selects the common DMA staging routine using --wrap.
#define $Sub$$sdsioClientSend __wrap_sdsioClientSend
#define $Super$$sdsioClientSend __real_sdsioClientSend
#include "../../board/DevKit-E8/sds_usb_tx.c"
