// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "RTE_Components.h"
#include CMSIS_device_header
#include "retarget_stdout.h"

/** Consume output locally so C library startup can run without a host or UART.
 */
int stdout_putchar(int ch) { return ch; }

#if defined(__ARMCOMPILER_VERSION)
/** Consume low-level Arm C library diagnostics without a debugger trap. */
void _ttywrch(int ch) { (void)ch; }

/** Park the core if the Arm C library terminates execution. */
_Noreturn void _sys_exit(int status) {
  (void)status;
  for (;;) {
    __WFI();
  }
}
#endif
