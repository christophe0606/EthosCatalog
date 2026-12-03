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

Select `fully_accurate` or `lower_accuracy` before building `DevKit-E8@SPAN_Demo`
for 3× or `DevKit-E8@SPAN_Demo_X2` for 2×. Program the matching model pair
into OSPI before loading the firmware. At startup the application checks the
model CRC, runs all eight methods on a reference tile, checks the output,
and presents that tile on the landscape LCD.

Both scales of the fully accurate and lower-accuracy releases passed this reference
tile, reached the SDS USB control loop and reported zero errors.
[Board startup counters](model/benchmark_demo_startup.json)

Each variant folder under `ai_layer/` retains its two post-Vela binaries,
`span_x2.pte` and `span_x3.pte`. The root layer holds the generated C, header,
and `.clayer.yml` for the selected pair. The C comments identify the source
PTEs, and the C pointer maps the primary PTE directly from OSPI.

From the repository root, select the variant before building. Then prepare
the model-only programming manifest using the `.cbuild-run.yml` for the
selected CMSIS target.

```powershell
$spanVariant = 'lower_accuracy'
uv run projects/span/model/package_variant.py $spanVariant
# Build the desired SPAN target in CMSIS before preparing the flash manifest.
uv run projects/span/model/package_variant.py $spanVariant --run out/EthosCatalog+DevKit-E8.cbuild-run.yml --algorithm board/flash/DevKit-E8_IS25WX.FLM
```

Use `out/span-<variant>-model.cbuild-run.yml` with the OSPI programming procedure.
To benchmark any variant, including `fully_quantized`, select it with the same
command and build `DevKit-E8@SPAN_Benchmark` at 3× or
`DevKit-E8@SPAN_Benchmark_X2` at 2×.
[OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)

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
Fully accurate tile times project to approximately 24–96 minutes per 2× image and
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

## Named-method board measurements

**Variant**, **PTE**, and **Method** identify the quantization recipe, compiled
model file, and exported method measured in each row.

- **ExecuTorch (ms)** is the wall-clock time for one method call, including
  CPU operators, all Ethos delegate invocations, and runtime overhead such as
  dispatch, synchronization, and tensor copies within the call.
- **Ethos (ms)** is the sum of hardware PMU time across all Ethos delegate
  invocations in that same call. It is already included in ExecuTorch time.
- **Max sampled error vs FP32** is the largest absolute difference among the
  first, middle, and last output elements compared with the corresponding
  FP32 stage on the same input tile.

Each timing column reports its own median across five calls. Subtracting the
medians gives an approximate remainder that includes CPU work and runtime
overhead.
[Original FP32 stage samples](model/benchmark_fp32_reference.json) · [Complete benchmark records](model/benchmark.yml)

| Variant | PTE | Method | ExecuTorch (ms) | Ethos (ms) | Max sampled error vs FP32 |
| --- | --- | --- | ---: | ---: | ---: |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `stem` | 8.843 | 0.858 | 0.0004031 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_0` | 2943.566 | 122.545 | 0.01229 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_1` | 2933.631 | 122.438 | 0.0040001 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_2` | 2938.372 | 122.379 | 0.0061474 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_3` | 2942.100 | 122.259 | 0.0019947 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_4` | 2943.685 | 122.153 | 0.0010023 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_5` | 2931.242 | 122.242 | 9.8409e-05 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `tail` | 112.757 | 14.927 | 0.00099519 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `stem` | 8.862 | 0.869 | 7.0758e-05 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_0` | 2936.250 | 122.546 | 0.018818 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_1` | 2954.669 | 122.486 | 0.022041 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_2` | 2945.767 | 122.511 | 0.031984 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_3` | 2941.334 | 122.354 | 0.023013 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_4` | 2950.666 | 122.222 | 0.0020639 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_5` | 2941.612 | 122.256 | 0.00015279 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `tail` | 70.631 | 10.610 | 0.0044534 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `stem` | 8.497 | 0.637 | 0.0018522 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_0` | 2924.093 | 118.270 | 0.023311 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_1` | 2946.971 | 118.269 | 0.044532 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_2` | 2938.959 | 118.267 | 0.089114 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_3` | 2934.098 | 118.260 | 0.029032 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_4` | 2943.676 | 118.191 | 0.010103 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_5` | 2931.042 | 118.207 | 0.00028448 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `tail` | 67.469 | 7.143 | 0.0061931 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `stem` | 8.509 | 0.637 | 0.00075947 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_0` | 2933.066 | 118.248 | 0.043842 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_1` | 2927.712 | 118.252 | 0.040383 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_2` | 2931.942 | 118.248 | 0.023959 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_3` | 2936.639 | 118.192 | 0.00044182 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_4` | 2937.290 | 118.136 | 0.0020841 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_5` | 2920.532 | 118.176 | 0.00033318 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `tail` | 108.076 | 9.953 | 0.0055779 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `stem` | 1.244 | 0.667 | 0.0015371 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_0` | 912.499 | 111.659 | 0.29239 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_1` | 914.153 | 111.790 | 0.11945 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_2` | 914.776 | 111.594 | 0.11966 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_3` | 914.078 | 111.663 | 0.49348 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_4` | 913.244 | 111.589 | 0.030467 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_5` | 913.634 | 111.726 | 0.0082015 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `tail` | 13.447 | 7.506 | 0.017866 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `stem` | 1.243 | 0.667 | 0.0033464 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_0` | 914.958 | 111.499 | 0.18043 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_1` | 912.762 | 111.752 | 0.17943 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_2` | 914.270 | 111.638 | 0.19072 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_3` | 914.113 | 111.571 | 0.15283 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_4` | 914.475 | 111.522 | 0.1938 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_5` | 912.168 | 111.516 | 0.0012848 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `tail` | 14.759 | 8.206 | 0.096322 |

[span-fully_accurate-x3]: ai_layer/fully_accurate/span_x3.pte
[span-fully_accurate-x2]: ai_layer/fully_accurate/span_x2.pte
[span-lower-accuracy-x2]: ai_layer/lower_accuracy/span_x2.pte
[span-lower-accuracy-x3]: ai_layer/lower_accuracy/span_x3.pte
[span-fully_quantized-x2]: ai_layer/fully_quantized/span_x2.pte
[span-fully_quantized-x3]: ai_layer/fully_quantized/span_x3.pte


### Complete tile

Each row gives one warmed-up tile measurement for a quantization variant and
upscaling factor. **Tile (s)** is the wall-clock time for all eight method
calls and their intermediate copies. **Ethos (ms)** is the sum of hardware
PMU time across all delegate invocations for that tile and is included in tile
time. The single-frame measurement below also includes stitching, SDS
transport, and display.

| Variant | Scale | Tile (s) | Ethos (ms) |
| --- | --- | ---: | ---: |
| `fully_accurate` | x3 | 17.755 | 749.802 |
| `fully_accurate` | x2 | 17.751 | 745.853 |
| `lower_accuracy` | x2 | 17.697 | 717.245 |
| `lower_accuracy` | x3 | 17.704 | 719.841 |
| `fully_quantized` | x2 | 5.499 | 678.194 |
| `fully_quantized` | x3 | 5.500 | 678.372 |

Global INT8 reduced tile time by about 3.2×. At 3×, 36 tiles still take about
198 seconds of inference for a 321×321 frame. The largest sampled RGB errors
against the original FP32 tile were 0.017866 at 2× and 0.096322 at 3× on the
unit RGB scale. Both runs passed the firmware execution, shape, repeatability
and PMU checks. The lower-accuracy variant saved at most 0.054 seconds per tile, so
the final demo uses the fully accurate model.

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
