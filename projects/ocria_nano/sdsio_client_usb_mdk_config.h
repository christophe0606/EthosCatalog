/* Copyright (c) 2025-2026 Arm Limited. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

/** Receive one SDS transfer without subdividing it into 8 KiB reads. */
#include "sds_config.h"

#define SDSIO_USB_DEVICE_INDEX 0
#define SDSIO_USB_INSTANCE 0
#define SDSIO_USB_TIMEOUT 3000U
#define SDSIO_USB_BULK_OUT_BUF_SIZE SDS_BUF_SIZE
