// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "camera_platform.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "Driver_CPI.h"
#include "RTE_Device.h"
#include "board_config.h"
#include "board_nodes.h"
#include "ethosu_driver.h"
#include "se_services_port.h"

#if RTE_MT9M114_CAMERA_SENSOR_MIPI_IMAGE_CONFIG != 3
#error "The minimal camera pipeline requires MT9M114 RGB565 VGA"
#endif

extern ARM_DRIVER_CPI Driver_CPI;

static struct ethosu_driver npu_driver;
static volatile uint32_t milliseconds;
static volatile uint32_t capture_events;
volatile uint32_t retinaface_minimal_npu_interrupts;

static const uint32_t camera_error_mask =
    ARM_CPI_EVENT_MIPI_CSI2_ERROR |
    ARM_CPI_EVENT_ERR_CAMERA_INPUT_FIFO_OVERRUN |
    ARM_CPI_EVENT_ERR_CAMERA_OUTPUT_FIFO_OVERRUN | ARM_CPI_EVENT_ERR_HARDWARE;

/** Supply a 1 ms deadline clock without a scheduler. */
void SysTick_Handler(void) { ++milliseconds; }

/** Complete the blocking U85 invocation using the driver's bare-metal
 * callbacks. */
void IRQ366_Handler(void) {
  ++retinaface_minimal_npu_interrupts;
  ethosu_irq_handler(&npu_driver);
}

static int initialize_npu(void) {
  // DevKit-E8 maps the secure, privileged U85 to NPU_HG and IRQ 366.
  const IRQn_Type irq = (IRQn_Type)366;
  NVIC_DisableIRQ(irq);
  const int status =
      ethosu_init(&npu_driver, (void *)NPU_HG_BASE, NULL, 0, 1, 1);
  if (!status) {
    // Peripheral reset can leave a pending NVIC interrupt from the last image.
    NVIC_ClearPendingIRQ(irq);
    __DSB();
    __ISB();
    NVIC_EnableIRQ(irq);
  }
  return status;
}

static void capture_callback(uint32_t events) { capture_events |= events; }

/** Enable the camera PHY with the DevKit-E8 board initialization sequence. */
static void enable_camera_phy(void) {
  const uint32_t power_mask = (1U << 0) | (1U << 4) | (1U << 8) | (1U << 12);
  const uint32_t isolation_mask = (1U << 1) | (1U << 5) | (1U << 9);
  // Switch on the supplies before releasing isolation.
  VBAT->PWR_CTRL &= ~power_mask;
  VBAT->PWR_CTRL &= ~isolation_mask;
}

int minimal_camera_init(void) {
  board_pins_config();
  board_gpios_config();
  se_services_port_init();
  board_clocks_config(CLKEN_HFOSC_MASK | CLKEN_CLK_100M_MASK);
  enable_camera_phy();

  run_profile_t profile = {0};
  uint32_t service_error = 0;
  if (SERVICES_get_run_cfg(se_services_s_handle, &profile, &service_error) !=
          SERVICES_REQ_SUCCESS ||
      service_error) {
    return -820;
  }
  profile.memory_blocks |= MRAM_MASK | SRAM0_MASK | SRAM1_MASK;
  // Keep the shared MIPI PHY supplies on when the run profile is reapplied.
  profile.phy_pwr_gating |=
      MIPI_PLL_DPHY_MASK | MIPI_TX_DPHY_MASK | MIPI_RX_DPHY_MASK | LDO_PHY_MASK;
  if (SERVICES_set_run_cfg(se_services_s_handle, &profile, &service_error) !=
          SERVICES_REQ_SUCCESS ||
      service_error) {
    return -821;
  }
  if (SERVICES_clocks_enable_clock(se_services_s_handle, CLKEN_HFOSCx2, true,
                                   &service_error) != SERVICES_REQ_SUCCESS ||
      service_error) {
    return -826;
  }

  int status = initialize_npu();
  if (status) {
    return status;
  }
  SystemCoreClockUpdate();
  if (SysTick_Config(SystemCoreClock / 1000U)) {
    return -822;
  }

  status = Driver_CPI.Initialize(capture_callback);
  if (!status) {
    status = Driver_CPI.PowerControl(ARM_POWER_FULL);
    if (!status) {
      status = Driver_CPI.Control(CPI_CAMERA_SENSOR_CONFIGURE, 0);
    }
    if (status) {
      Driver_CPI.PowerControl(ARM_POWER_OFF);
      Driver_CPI.Uninitialize();
    }
  }
  return status;
}

static int start_capture(uint16_t *pixels) {
  capture_events = 0;
  // Stop resets the driver's configuration between single-shot requests.
  int status = Driver_CPI.Control(CPI_CONFIGURE, 0);
  if (!status) {
    status = Driver_CPI.Control(CPI_EVENTS_CONFIGURE,
                                ARM_CPI_EVENT_CAMERA_CAPTURE_STOPPED |
                                    camera_error_mask);
  }
  if (status) {
    return status;
  }
  // Relinquish cached CPU lines before the camera DMA starts writing.
  SCB_CleanInvalidateDCache_by_Addr((uint32_t *)pixels, BOARD_CAMERA_BYTES);
  __DSB();
  return Driver_CPI.CaptureFrame((uint8_t *)pixels);
}

int minimal_camera_capture(uint16_t *pixels) {
  if (!pixels || (uintptr_t)pixels % 32U) {
    return -823;
  }
  int status = start_capture(pixels);
  if (status == ARM_DRIVER_ERROR_BUSY) {
    // Recover from capture state retained across a warm firmware reset.
    status = Driver_CPI.Stop();
    if (!status) {
      status = start_capture(pixels);
    }
  }
  if (status) {
    return status;
  }

  const uint32_t started = milliseconds;
  const uint32_t complete = ARM_CPI_EVENT_CAMERA_CAPTURE_STOPPED;
  while (!(capture_events & (complete | camera_error_mask)) &&
         milliseconds - started < 500U) {
    // The periodic tick also wakes the core when an event races with WFI.
    __WFI();
  }
  const uint32_t events = capture_events;
  status = Driver_CPI.Stop();
  if (events & camera_error_mask) {
    return -824;
  }
  if (!(events & complete)) {
    return -825;
  }
  if (status) {
    return status;
  }
  SCB_InvalidateDCache_by_Addr((uint32_t *)pixels, BOARD_CAMERA_BYTES);
  __DSB();
  return 0;
}
