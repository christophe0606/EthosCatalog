/* Copyright (c) 2025-2026 Arm Limited. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

/** SDS 3.1.0 stream configuration for full LCD frame replay.
 *  Larger host reads amortize the USB command round trip over more pixels.
 */
#define SDS_MAX_STREAMS 16U
#define SDS_BUF_SIZE (64U * 1024U)
#define SDS_THREAD_STACK_SIZE 1024
#define SDS_THREAD_PRIORITY osPriorityNormal1
#define SDS_OPEN_TIMEOUT 3000U
#define SDS_CLOSE_TIMEOUT 3000U
#define SDS_IO_TRANSFER_SIZE SDS_BUF_SIZE
