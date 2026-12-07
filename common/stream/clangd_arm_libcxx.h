// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Arm Compiler supplies these markers as built-ins. clangd does not inherit
// them when it checks a shared file outside the project's .clangd scope.
// Arm's libc++ supplies its settings in __config instead of __config_site.
#if defined(__arm__) && !defined(__ARMCOMPILER_VERSION) && \
    __has_include(<__config>) && !__has_include(<__config_site>)
#define __ARMCOMPILER_VERSION 1
#define __ARMCOMPILER_LIBCXX 1
#define __ESCAPE__
#endif
