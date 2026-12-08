// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

// LLD uses --wrap for the same board staging routine that armlink selects
// using its $Sub$$ and $Super$$ prefixes.
#define $Sub$$sdsioClientSend __wrap_sdsioClientSend
#define $Super$$sdsioClientSend __real_sdsioClientSend
#include "../../board/DevKit-E8/sds_usb_tx.c"
