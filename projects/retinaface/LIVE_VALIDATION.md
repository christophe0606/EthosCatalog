# DevKit-E8 validation

## OSPI bring-up

`RetinaFace_ProgramModel` reached `model_programming_wait` on the M55_HP core.
The programming-ready flag was 1, startup stage was 5 and both startup errors
were zero. The flash call for the 28,475,632-byte A8W8 model exceeded the
300-second client observation window. The subsequent Release image verified
the complete model in place. `retinaface_model_verified` was 1 and the CRC32
was `0x02AB4F12`, which matches the build-time value. This verifies the flash
contents independently of the programming tool response.

## SDS USB bring-up

The initial Release image reached `osRtxErrorNotify` with
`osRtxErrorISRQueueOverflow` while the USB interrupt handler set a thread
flag. The capture count was zero. The application now places the USB
endpoint-zero, SDS bulk receive and staged send buffers in the linker’s
nonsecure USB DMA region, following the existing E8 SDS configuration.

With that placement, the host connected and opened the stream. A8W8 demo
build `b-10`, loaded in job `d-11`, still timed out on the first complete
200 KiB record. SDS 3.1 reads the stream into its ring in 8 KiB transfers.
After a refill stalls, consuming a complete record re-arms the read worker.
The fixture now splits each image into 32 records of 6,400 bytes so the
application can consume and replenish the ring as strips arrive. The frame
goes to inference only after all strip timestamps and sizes pass validation.

During the segmented test, the debugger found the expected host data in the
USB staging block. The ring contents in SRAM1 were zero. Moving the
CPU-only ring to local RAM and the assembled image to SRAM0 let all 120
frames finish in `b-21`/`d-22`, with no timestamp gaps. The model input and
LCD buffers in SRAM1 still read as zero, so that run did not verify the
detector or display output. The display initializer now retains
`SRAM1_MASK` when it sets the board power profile, matching the repository's
working LCD demos that use SRAM1.

The SDS Release baseline build `b-29`, execution `d-30`, completed all 120
captures, forwards and LCD releases. It reached timeslot 11900 ms with
zero dropped frames and zero pipeline errors. The last image had 15
detected faces and the peak was 16. The LCD framebuffer preserved the
RGB565 fixture corner `0x2145` and a decoded box corner `0xf800` in the
rotated landscape coordinates. End-to-end playback sustained 3.13 FPS
over 38.356 seconds.

The float-input SDS Release build `b-36`, execution `d-37`, uses a 256 KiB
CPU-only receive ring in DTCM. USB can prefetch a full 200 KiB image during
inference. Playback completed 120 captures, forwards and LCD releases over
33.303 seconds (3.60 FPS), with no dropped frames or pipeline errors. The
mean frame interval fell from 319.63 ms to 277.53 ms. The last image had 15
detected faces and the peak was 16. The debugger again verified the fixture
corner `0x2145` and box corner `0xf800` in the LCD framebuffer.
[Final SDS timing and framebuffer samples](model/evidence/board_lower_accuracy_sds.json)

## Camera

The camera Release baseline build `b-27`, execution `d-28`, completed 67
captures, inferences and LCD releases over 27.169 seconds (2.47 FPS).
The CPI reported zero errors and zero timeouts. The sampled scene was black,
and the run produced zero face detections.

The float-input camera Release build `b-34`, execution `d-35`, acquires the next
snapshot after the graph copies the current image into its letterbox
buffer. It completed 117 LCD releases over 38.102 seconds (3.07 FPS).
The mean frame interval fell from 405.51 ms to 325.66 ms. The longest
measured capture-to-LCD interval was 649.84 ms with acquisition one frame
ahead. Camera diagnostics reported two MIPI events during initialization,
zero events during acquisition and zero capture timeouts.

The live scene sampled as black during timing. A separate DMA check showed
that the next snapshot overwrote a CPU-written `0xa5a5` marker with black
in the SRAM1 camera buffer. A separate check passed a 640×480 RGB565 fixture
to the camera letterbox after DMA. The decoder found 12 faces, and the LCD
framebuffer held the expected fixture corner `0x2145` and box corner
`0xf800`. [Final camera timing, DMA and overlay checks](model/evidence/board_lower_accuracy_camera.json)

Both float-input runs verified the deployed A8W4 model CRC `0x1BC9E5D5` at
100 MHz OSPI.

## INT8-input runs

Both INT8 workloads verified the inline A8W4 PTE CRC `0x1E4013BB` at
100 MHz OSPI. The same dense model now accepts INT8 RGB directly from
preprocessing. [INT8 input conversion](model/CONVERSION.md#int8-input)

For the isolated forward benchmark, open the board's UART4 console at
115200 baud, 8N1, then load and run `DevKit-E8@RetinaFace_Benchmark`.
The `RETINAFACE_BENCH`, `RETINAFACE_MEMORY` and `RETINAFACE_SAMPLE`
lines are emitted after measurement. The same counters remain available
in the debugger.

Build `b-59`, execution `r-60`, completed five timed forwards after one
warm-up. Median wall time was 212.43 ms and Ethos time was 211.43 ms. All
five samples matched the 16 reference faces at minimum IoU 0.906, with
zero PMU overflows. [Isolated INT8 samples](model/evidence/board_lower_accuracy_int8.json)

SDS Release build `b-53`, execution `r-62`, displayed 120 of 120 frames
in 29.268 seconds (4.10 FPS). The final frame had 15 faces and the peak
was 16. The active framebuffer contained the expected `0x2145` image
pixel and `0xf800` at the same box corner as the float-input run. The
debugger attached before this playback and the target ran uninterrupted
through the measured interval.
[INT8 SDS timing and framebuffer samples](model/evidence/board_lower_accuracy_int8_sds.json)

Camera Release build `b-55`, execution `d-56`, completed 129 LCD
releases in 37.803 seconds (3.41 FPS), with zero capture errors and
timeouts. The timing run counted zero faces in the live scene. The
longest measured forward was 212.47 ms.
[INT8 camera timing](model/evidence/board_lower_accuracy_int8_camera.json)

[Frame-rate bottlenecks](README.md#frame-rate-bottlenecks)
