/* Copyright 2026 Arm Limited and/or its affiliates.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "RTE_Components.h"
#include CMSIS_device_header

#include "app_mem_regions.h"
#include "mram_model_region.h"
#include <stdint.h>

#ifdef RTE_SDS_IO
#include "se_services_port.h"
#endif

/** Apply one Normal read-only, execute-never mapping to the model reservation.
 *  The pack's MPU splits MRAM at the old user boundary. Retain the executable
 *  region's original start, permissions and attribute and shorten its limit.
 */
int app_prepare(void) {
  const uint32_t regions =
      (MPU->TYPE & MPU_TYPE_DREGION_Msk) >> MPU_TYPE_DREGION_Pos;
  uint32_t code_region = regions, user_region = regions;
  uint32_t code_rbar = 0, code_rlar = 0;
  const uint32_t saved_region = MPU->RNR;
  const uint32_t interrupts = __get_PRIMASK();
  __disable_irq();

  for (uint32_t region = 0; region < regions; ++region) {
    MPU->RNR = region;
    const uint32_t rbar = MPU->RBAR;
    const uint32_t rlar = MPU->RLAR;
    if (!(rlar & MPU_RLAR_EN_Msk)) {
      continue;
    }
    if ((rbar & MPU_RBAR_BASE_Msk) == APP_MRAM_HE_BASE &&
        (rlar & MPU_RLAR_LIMIT_Msk) ==
            ((APP_MRAM_USER_BASE - 1U) & MPU_RLAR_LIMIT_Msk)) {
      code_region = region;
      code_rbar = rbar;
      code_rlar = rlar;
    } else if ((rbar & MPU_RBAR_BASE_Msk) == APP_MRAM_USER_BASE &&
               (rlar & MPU_RLAR_LIMIT_Msk) ==
                   ((OCRIA_MRAM_MODEL_LIMIT - 1U) & MPU_RLAR_LIMIT_Msk)) {
      user_region = region;
    }
  }
  const int found = code_region < regions && user_region < regions;
  if (found) {
    const uint32_t attr =
        (code_rlar & MPU_RLAR_AttrIndx_Msk) >> MPU_RLAR_AttrIndx_Pos;
    __DMB();
    ARM_MPU_SetRegion(code_region, code_rbar,
                      ARM_MPU_RLAR(OCRIA_MRAM_MODEL_BASE - 1U, attr));
    ARM_MPU_SetRegion(
        user_region,
        ARM_MPU_RBAR(OCRIA_MRAM_MODEL_BASE, ARM_MPU_SH_NON, 1, 1, 1),
        ARM_MPU_RLAR(OCRIA_MRAM_MODEL_LIMIT - 1U, attr));
    __DSB();
    __ISB();
  }
  MPU->RNR = saved_region;
  __set_PRIMASK(interrupts);
  if (!found) {
    return -310;
  }

#ifdef RTE_SDS_IO
  // The demo touches its SRAM1 frame buffers before starting the LCD driver.
  run_profile_t profile = {0};
  uint32_t service_error = 0;
  if (SERVICES_get_run_cfg(se_services_s_handle, &profile, &service_error) !=
          SERVICES_REQ_SUCCESS ||
      service_error != 0U) {
    return -311;
  }
  profile.memory_blocks |= SRAM1_MASK;
  if (SERVICES_set_run_cfg(se_services_s_handle, &profile, &service_error) !=
          SERVICES_REQ_SUCCESS ||
      service_error != 0U) {
    return -312;
  }
#endif
  return 0;
}
