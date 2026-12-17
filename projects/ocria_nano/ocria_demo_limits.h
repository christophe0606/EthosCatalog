// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

/** Bound crop latency and storage for one page. */
#define OCRIA_MAX_LINES 16
/** Each of 80 CTC steps can emit a four-byte UTF-8 code point, plus newline. */
#define OCRIA_TEXT_BYTES (OCRIA_MAX_LINES * (80 * 4 + 1))
#define OCRIA_LCD_WIDTH 480
#define OCRIA_LCD_HEIGHT 800
/** The source is landscape while the panel scans native portrait rows. */
#define OCRIA_PAGE_WIDTH OCRIA_LCD_HEIGHT
#define OCRIA_PAGE_HEIGHT OCRIA_LCD_WIDTH
