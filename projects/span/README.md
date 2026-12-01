---
category: image
description: Pretrained SPAN image super-resolution at 2× and 3× on DevKit-E8, with SDS USB replay and landscape LCD display.
catalog: false
---

# SPAN super-resolution on Alif DevKit-E8

**Port status.** SPAN missed the real-time requirement on the DevKit-E8 and is
excluded from the catalog. Both pretrained scales ran on the NPU. A follow-up
USB replay captured one full 3× frame for timing and RGB PSNR.

## License

**Noncommercial use only.** The upstream Sliding Proxy Attention Network implementation and pretrained weights are licensed under CC BY-NC 4.0. This restriction applies to the adapted SPAN implementation and the model artifacts derived from those weights. Preserve the upstream attribution and license with any reuse. [SPAN upstream license](https://github.com/zononhzy/SPAN/blob/4f4eeb5a0d3e43664f192561acc5a503253a0cc8/LICENSE.txt) · [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/)

The port uses the models published by Zhenyu Hu, Wanjie Sun, and Zhenzhong Chen for *Lightweight Image Super-Resolution with Sliding Proxy Attention Network*. The source and checkpoints are pinned to upstream revision `4f4eeb5a0d3e43664f192561acc5a503253a0cc8`. [SPAN source and pretrained weights](https://github.com/zononhzy/SPAN/tree/4f4eeb5a0d3e43664f192561acc5a503253a0cc8)

## Board setup

`DevKit-E8@SPAN_ProgramModel` builds the MRAM firmware that prepares OSPI.
On the replacement board it reached `model_programming_wait` with
`model_programming_ready = 1`, `app_stage = 5` and both error fields zero.
[OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)

## USB image demo

Build and load `DevKit-E8@SPAN_Demo` for 3× or `DevKit-E8@SPAN_Demo_X2`
for 2×. Program the corresponding model into OSPI first. At startup the
application checks the model CRC, runs all eight methods on a reference tile,
checks the output, and presents that tile on the landscape LCD.

USB SDS replays packed RGB888 frames on `Span_In` and captures reconstructed
RGB888 frames with their input timestamps on `Span_Out`. Use
`test_data/span.sdsio.yml` for the smaller size and
`test_data/span-large.sdsio.yml` for the larger size. Both input and output
are square.

| Build | Input edge | Output edge | Model tiles per image |
| --- | ---: | ---: | ---: |
| 2× | 160 | 320 | 81 |
| 2× | 320 | 640 | 324 |
| 3× | 107 | 321 | 36 |
| 3× | 213 | 639 | 144 |

The event thread reconstructs one image at a time. CPU nodes prepare and stitch
one tile around each ExecuTorch call, and the supervisor keeps the USB control
heartbeat active during inference. The next input is requested
after the previous image reaches the record and display nodes. The LCD scales
large images to fit while the capture retains every reconstructed pixel.
Measured tile times project to approximately 24–96 minutes per 2× image and
43 minutes for a 639×639 image at 3×, plus stitching and image transport.
[Tile benchmark measurements](model/benchmark.yml)

`spanDemoStats` exposes debugger-readable startup state, tile and frame
counts, last frame timing in kernel ticks, and error counters. Startup state
4 means the reference tile passed and reached the LCD. State 5 means SDS USB
initialization completed. Playback proceeds as frames complete, and
`io_timeouts` counts missed SDS buffer deadlines. Divide
`timer_hz` by `last_frame_ticks` for the board's most recent completed
frame rate. For a complete captured playlist, divide
`recorded_frames * timer_hz` by `session_ticks` to include stream open and
close. Use capture throughput only when every expected record is present,
`recorded_frames` matches the playlist length, and the stream and transport
error fields are zero.

## Single-frame board measurement

The 3× demo replayed one 107 × 107 RGB input from holdout `1916.10` and
captured one 321 × 321 RGB frame. The firmware completed 36 tiles, reported one
LCD presentation, and logged zero model, display, stream and transport errors.

| Metric | Result |
| --- | ---: |
| Full-frame time from replay request through capture and display | 640.357 s |
| Complete SDS session including stream open and close | 642.068 s |
| Frame rate equivalent for this frame | 0.001562 fps |
| Captured RGB PSNR against the high-resolution reference | 30.345 dB |
| Original full-frame PyTorch RGB PSNR on the same input | 30.434 dB |

[Board counters and capture checksum](model/benchmark_sds_usb_evidence.json)

## Holdout images and capture scoring

The five holdouts and five calibration images are CC0 textile photographs.
They provide paired LR and HR RGB images for both reconstruction scales.
[Sources and preprocessing](model/fixtures/README.md)

Connect the DevKit-E8 MCU USB Device port to the host with a data cable.
Windows enumerates it as **SDSIO-Client**. The host replay uses the ARM SDS
3.1.0 pack and the Python packages `ifaddr`, `libusb1`, `pyserial` and `pyyaml`.

Run this one-image check from the repository root with the 3× demo loaded.
It replays a 107 × 107 holdout and records the full 321 × 321 reconstruction.

```powershell
New-Item -ItemType Directory -Path tmp/span-replay-x3-321 -Force | Out-Null
.venv/Scripts/python.exe projects/span/model/sds_fixtures.py prepare tmp/span-replay-x3-321/Span_In.0.sds --scale 3 --input-edge 107 --limit 1
.venv/Scripts/python.exe "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py" --control projects/span/test_data/span.sdsio.yml --workdir tmp/span-replay-x3-321 --playback --exit-after-playback --no-progress-info
.venv/Scripts/python.exe projects/span/model/sds_fixtures.py compare tmp/span-replay-x3-321/Span_Out.0.p.sds --scale 3 --input-edge 107 --limit 1
```

For the larger image use `span-large.sdsio.yml` and the input edge from the
table. Omit `--limit 1` in both fixture commands to process all five holdouts.
Use a fresh work directory for each capture. Each SDS record contains one
interleaved byte RGB image. The scorer checks every record size and timeslot,
then reports full-image RGB PSNR against the HR crop.
