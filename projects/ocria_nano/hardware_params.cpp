// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "hardware_params.h"

#include "RTE_Components.h"
#include CMSIS_device_header
#include "BufferEvent.hpp"
#include "Driver_CDC200.h"
#include "ImageFormat.h"
#include "StreamBufferPool.hpp"
#include "StreamRunState.hpp"
#include "app_mem_regions.h"
#include "app_params.h"
#include "board_nodes.h"
#include "nodes_impl/OcriaPage.hpp"
#include "ocria_demo_limits.h"
#include "ocria_image.hpp"
#include "sds_nodes/SdsRunService.hpp"
#include "se_services_port.h"

#include <cstdio>
#include <cstring>

extern "C" {
extern ARM_DRIVER_CDC200 Driver_CDC200;
volatile OcriaDemoStats ocria_demo_stats;
}

namespace {
constexpr uint32_t pictureBytes =
    OCRIA_PAGE_WIDTH * OCRIA_PAGE_HEIGHT * sizeof(uint16_t);
constexpr uint32_t lcdPixels = OCRIA_LCD_WIDTH * OCRIA_LCD_HEIGHT;
constexpr uint32_t replayTimeoutSeconds = 5;
// A recorder must leave the event worker within the one-second park window.
constexpr uint32_t recordingTimeoutMs = 500;
constexpr uint32_t fastModeFlag = 1U << 0;
constexpr uint32_t playlistFlagSettleMs = 250;

StreamRunState run;
bool displayStarted;

// Place the complete SDS input record in SRAM0. The pool and staging below
// stay in SRAM1 alongside the two scanout buffers.
alignas(32) uint8_t inputRing[768 * 1024]
    __attribute__((section(".bss.ai_pool")));
alignas(32) uint8_t imageRing[768 * 1024]
    __attribute__((section(".bss.ai_pool")));
alignas(32) uint16_t framebuffers[2][lcdPixels]
    __attribute__((section(".bss.ocria_app")));
alignas(32) float input[3 * ocria::image_pixels]
    __attribute__((section(".bss.ocria_app")));
alignas(32) uint8_t textRing[16 * 1024]
    __attribute__((section(".bss.ocria_app")));
stream_buffer::PoolStorage<1, pictureBytes + sizeof(buffer::ImageMetadata)>
    pictures __attribute__((section(".bss.ocria_app")));
stream_buffer::PoolStorage<1, OCRIA_TEXT_BYTES> text
    __attribute__((section(".bss.ocria_app")));
ocria::PageWorkspace workspace __attribute__((section(".bss.ocria_app")));

static_assert(sizeof(inputRing) >= pictureBytes + 2 * sizeof(uint32_t));
static_assert(sizeof(imageRing) >= pictureBytes + 2 * sizeof(uint32_t));
static_assert(sizeof(textRing) >= OCRIA_TEXT_BYTES + 2 * sizeof(uint32_t));
static_assert(sizeof(framebuffers) + sizeof(input) + sizeof(textRing) +
                  sizeof(pictures) + sizeof(text) + sizeof(workspace) <=
              APP_SRAM1_SIZE);
SdsSession::Endpoint playback{"OCRia_In", inputRing, sizeof(inputRing)};
SdsSession::Endpoint recorders[]{
    {"OCRia_Text", textRing, sizeof(textRing)},
    {"OCRia_Annotated", imageRing, sizeof(imageRing)},
};

/** Preserve visible progress at the end of a pattern, including empty ones. */
class PlaybackService final : public SdsRunService {
public:
  PlaybackService()
      : SdsRunService(&playback, recorders, std::size(recorders), config()) {}

private:
  static Config config() {
    Config settings;
    settings.clearFlagsOnClose = fastModeFlag;
    settings.playbackFlagSettleMs = playlistFlagSettleMs;
    return settings;
  }

  void onHostFlags(uint32_t flags) override {
    constexpr uint32_t start =
        SDS_FLAG_ALIVE | SDS_FLAG_START | SDS_FLAG_PLAYBACK;
    if (!active_ && (flags & start) == start &&
        !(flags & (SDS_FLAG_RESET | SDS_FLAG_TERMINATE))) {
      // This hook runs immediately before the service attempts to open both
      // endpoints. Measure from the successful attempt through final close.
      startTick_ = osKernelGetTickCount();
    }
  }

  void onRunStarted() override {
    active_ = true;
    // The shared service has opened the input and exchanged playlist flags
    // after its settle delay. Workers are still parked here.
    ocria_demo_stats.fastMode = (sdsFlags & fastModeFlag) != 0;
    ocria_demo_stats.detected = 0;
    ocria_demo_stats.recognized = 0;
    ocria_demo_stats.presented = 0;
    ocria_demo_stats.completed = 0;
    ocria_demo_stats.patternTicks = 0;
    ocria_demo_stats.firstRecordTick = 0;
    ocria_demo_stats.lastRecordTick = 0;
    ocria_demo_stats.detectorTimerTicks = 0;
    ocria_demo_stats.recognizerTimerTicks = 0;
    ocria_demo_stats.displayTimerTicks = 0;
    ocria_demo_stats.recorderTimerTicks = 0;
    ocria_demo_stats.lastTimeslot = 0;
    ocria_demo_stats.lastLineCount = 0;
    ocria_demo_stats.runResult = CG_SUCCESS;
    ocria_demo_stats.closeStatus = SDS_OK;
  }

  void onRunFinished(int result, int closeStatus) override {
    const uint32_t elapsed = osKernelGetTickCount() - startTick_;
    active_ = false;
    auto &stats = ocria_demo_stats;
    ++ocria_demo_stats.patternCount;
    stats.patternTicks = elapsed;
    stats.runResult = result;
    stats.closeStatus = closeStatus;
    const uint32_t tickHz = osKernelGetTickFreq();
    const uint32_t timerHz = osKernelGetSysTimerFreq();
    const auto milliseconds = [timerHz](uint64_t ticks) {
      return static_cast<unsigned long long>(1000ULL * ticks / timerHz);
    };
    const uint64_t milliFps =
        elapsed ? 1000ULL * stats.completed * tickHz / elapsed : 0;
    // Preserve the full pattern time and report completed-page spacing during
    // a burst. The latter excludes the first read and the final recorder flush.
    const uint32_t steadyTicks = stats.lastRecordTick - stats.firstRecordTick;
    const uint64_t steadyMilliFps =
        steadyTicks ? 1000ULL * (stats.completed - 1) * tickHz / steadyTicks
                    : 0;
    const uint64_t firstMs =
        stats.completed
            ? 1000ULL * (stats.firstRecordTick - startTick_) / tickHz
            : 0;
    std::printf(
        "OCRia pattern=%lu mode=%s complete=%lu displayed=%lu "
        "wall_ms=%llu fps=%llu.%03llu first_ms=%llu steady_fps=%llu.%03llu "
        "detect=%lu/%llums "
        "recognize=%lu/%llums lcd_ms=%llu text_record_ms=%llu eof=%d result=%d "
        "close=%d\n",
        static_cast<unsigned long>(stats.patternCount),
        stats.fastMode ? "fast" : "detail",
        static_cast<unsigned long>(stats.completed),
        static_cast<unsigned long>(stats.presented), 1000ULL * elapsed / tickHz,
        static_cast<unsigned long long>(milliFps / 1000),
        static_cast<unsigned long long>(milliFps % 1000),
        static_cast<unsigned long long>(firstMs),
        static_cast<unsigned long long>(steadyMilliFps / 1000),
        static_cast<unsigned long long>(steadyMilliFps % 1000),
        static_cast<unsigned long>(stats.detected),
        milliseconds(stats.detectorTimerTicks),
        static_cast<unsigned long>(stats.recognized),
        milliseconds(stats.recognizerTimerTicks),
        milliseconds(stats.displayTimerTicks),
        milliseconds(stats.recorderTimerTicks), run.endOfInput, result,
        closeStatus);
  }

  uint32_t startTick_ = 0;
  bool active_ = false;
};

PlaybackService service;

} // namespace

extern "C" int hardware_params_init(HardwareParams *hardware) {
  hardware->stats = &ocria_demo_stats;
  hardware->run = &run;
  hardware->input = input;

  std::memset(framebuffers, 0, sizeof(framebuffers));
  displayStarted = true; // Clean up partial driver initialization on error.
  const int displayStatus =
      lcd_init_display_window(framebuffers[0], 0, OCRIA_LCD_WIDTH, SRAM1_MASK);
  if (displayStatus != CG_SUCCESS)
    return displayStatus;
  hardware->framebuffers[0] = framebuffers[0];
  hardware->framebuffers[1] = framebuffers[1];

  const uint32_t ticks = osKernelGetTickFreq();
  appParams.capture.pool = pictures.init("OCRia RGB565 frame");
  appParams.capture.pictureBytes = pictureBytes;
  appParams.capture.playback.timeoutTicks = replayTimeoutSeconds * ticks;
  appParams.capture.format = IMAGE_FORMAT_RGB565;
  appParams.capture.width = OCRIA_PAGE_WIDTH;
  appParams.capture.height = OCRIA_PAGE_HEIGHT;
  appParams.boxes.workspace = &workspace;
  appParams.lines.textPool = text.init("OCRia UTF-8 page");
  appParams.record.timeoutTicks = (recordingTimeoutMs * ticks + 999U) / 1000U;
  appParams.record_image.pictureBytes = pictureBytes;
  appParams.record_image.format = IMAGE_FORMAT_RGB565;
  appParams.record_image.recording.timeoutTicks = appParams.record.timeoutTicks;
  if (!appParams.capture.pool || !appParams.lines.textPool)
    return CG_MEMORY_ALLOCATION_FAILURE;

  const int sdsStatus = service.init(&run);
  if (sdsStatus != SDS_OK)
    return sdsStatus;
  hardware->sds = &service.session();
  hardware->service = &service;

  // Establish the LCD power profile and USB state before creating persistent
  // ExecuTorch values in the SRAM0 arena used by both model methods.
  return ocria_demo_model_init(hardware) ? CG_SUCCESS : CG_INIT_FAILURE;
}

extern "C" void hardware_params_uninit(HardwareParams *hardware) {
  if (hardware->sds)
    service.uninit();
  for (auto *pool : {&appParams.capture.pool, &appParams.lines.textPool}) {
    if (*pool)
      osMemoryPoolDelete(*pool);
    *pool = nullptr;
  }
  appParams.boxes.workspace = nullptr;
  if (displayStarted) {
    Driver_CDC200.Stop();
    Driver_CDC200.PowerControl(ARM_POWER_OFF);
    Driver_CDC200.Uninitialize();
    displayStarted = false;
  }
  *hardware = {};
}
