// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0

#include "app_sizes.h"

#if RETINAFACE_GRAPH_USES_SDS
// AC6 uses linker symbol substitution. LLD uses --wrap for the same helper.
#ifndef __ARMCOMPILER_VERSION
#define $Sub$$sdsioClientSend __wrap_sdsioClientSend
#define $Super$$sdsioClientSend __real_sdsioClientSend
#endif
#include "../../board/DevKit-E8/sds_usb_tx.c"
#endif
