---
category: image
description: Pretrained SPAN image super-resolution at 2× and 3× on DevKit-E8, with SDS USB replay and landscape LCD display.
catalog: false
---

# SPAN super-resolution on Alif DevKit-E8

**Port status.** SPAN missed the real-time requirement on the DevKit-E8 and is
excluded from the catalog. Both pretrained scales ran on the NPU.

## License

**Noncommercial use only.** The upstream Sliding Proxy Attention Network implementation and pretrained weights are licensed under CC BY-NC 4.0. This restriction applies to the adapted SPAN implementation and the model artifacts derived from those weights. Preserve the upstream attribution and license with any reuse. [SPAN upstream license](https://github.com/zononhzy/SPAN/blob/4f4eeb5a0d3e43664f192561acc5a503253a0cc8/LICENSE.txt) · [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/)

The port uses the models published by Zhenyu Hu, Wanjie Sun, and Zhenzhong Chen for *Lightweight Image Super-Resolution with Sliding Proxy Attention Network*. The source and checkpoints are pinned to upstream revision `4f4eeb5a0d3e43664f192561acc5a503253a0cc8`. [SPAN source and pretrained weights](https://github.com/zononhzy/SPAN/tree/4f4eeb5a0d3e43664f192561acc5a503253a0cc8)

## Board setup

`DevKit-E8@ProgramModel` builds the MRAM firmware that prepares OSPI.
On the replacement board it reached `model_programming_wait` with
`model_programming_ready = 1`, `app_stage = 5` and both error fields zero.
[OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)

## USB image demo

Select `fully_accurate` or `lower_accuracy` before building `DevKit-E8@Demo`
for 3× or `DevKit-E8@Demo_X2` for 2×. Program the matching model pair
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
uv run projects/span/model/package_variant.py $spanVariant --run out/span+DevKit-E8.cbuild-run.yml --algorithm board/flash/DevKit-E8_IS25WX.FLM
```

Use `out/span-<variant>-model.cbuild-run.yml` with the OSPI programming procedure.
To benchmark any variant, including `fully_quantized`, select it with the same
command and build `DevKit-E8@Benchmark` at 3× or
`DevKit-E8@Benchmark_X2` at 2×.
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

The timing tables cover Vela 5.2 board runs. The benchmark records retain
the SHA-256 of each measured PTE.

**Variant**, **PTE**, and **Method** identify the quantization recipe, compiled
model file, and exported method measured in each row.

- **ExecuTorch (ms)** is the wall-clock time for one method call, including
  CPU operators, all Ethos delegate invocations, and runtime overhead such as
  dispatch, synchronization, and tensor copies within the call.
- **Ethos (ms)** is the sum of hardware PMU time across all Ethos delegate
  invocations in that same call. It is already included in ExecuTorch time.

Each timing column reports its own median across five calls. Subtracting the
medians gives an approximate remainder that includes CPU work and runtime
overhead.
[Complete benchmark records](model/benchmark.yml)

| Variant | PTE | Method | Vela | ExecuTorch (ms) | Ethos (ms) |
| --- | --- | --- | --- | ---: | ---: |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `stem` | 5.2.0 | 8.682 | 0.858 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_0` | 5.2.0 | 3109.685 | 122.530 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_1` | 5.2.0 | 3100.321 | 122.423 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_2` | 5.2.0 | 3104.807 | 122.364 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_3` | 5.2.0 | 3108.602 | 122.244 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_4` | 5.2.0 | 3109.966 | 122.139 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `sptb_5` | 5.2.0 | 3097.725 | 122.226 |
| `fully_accurate` | [x3][span-fully_accurate-x3] | `tail` | 5.2.0 | 110.168 | 14.927 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `stem` | 5.2.0 | 8.693 | 0.869 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_0` | 5.2.0 | 3101.984 | 122.531 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_1` | 5.2.0 | 3120.305 | 122.471 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_2` | 5.2.0 | 3111.762 | 122.496 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_3` | 5.2.0 | 3107.443 | 122.339 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_4` | 5.2.0 | 3116.584 | 122.207 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `sptb_5` | 5.2.0 | 3107.603 | 122.241 |
| `fully_accurate` | [x2][span-fully_accurate-x2] | `tail` | 5.2.0 | 68.011 | 10.610 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `stem` | 5.2.0 | 8.352 | 0.637 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_0` | 5.2.0 | 3094.374 | 118.256 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_1` | 5.2.0 | 3116.375 | 118.257 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_2` | 5.2.0 | 3108.368 | 118.254 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_3` | 5.2.0 | 3102.828 | 118.246 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_4` | 5.2.0 | 3112.515 | 118.179 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `sptb_5` | 5.2.0 | 3100.603 | 118.193 |
| `lower_accuracy` | [x2][span-lower-accuracy-x2] | `tail` | 5.2.0 | 65.203 | 7.143 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `stem` | 5.2.0 | 8.352 | 0.636 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_0` | 5.2.0 | 3103.110 | 118.248 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_1` | 5.2.0 | 3096.705 | 118.252 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_2` | 5.2.0 | 3100.535 | 118.248 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_3` | 5.2.0 | 3104.785 | 118.191 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_4` | 5.2.0 | 3104.995 | 118.136 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `sptb_5` | 5.2.0 | 3089.812 | 118.176 |
| `lower_accuracy` | [x3][span-lower-accuracy-x3] | `tail` | 5.2.0 | 105.793 | 9.953 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `stem` | 5.2.0 | 0.835 | 0.667 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_0` | 5.2.0 | 118.430 | 118.185 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_1` | 5.2.0 | 118.450 | 118.204 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_2` | 5.2.0 | 118.407 | 118.161 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_3` | 5.2.0 | 118.361 | 118.113 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_4` | 5.2.0 | 118.351 | 118.103 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `sptb_5` | 5.2.0 | 118.375 | 118.127 |
| `fully_quantized` | [x2][span-fully_quantized-x2] | `tail` | 5.2.0 | 7.823 | 7.506 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `stem` | 5.2.0 | 0.836 | 0.667 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_0` | 5.2.0 | 118.431 | 118.185 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_1` | 5.2.0 | 118.514 | 118.268 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_2` | 5.2.0 | 118.409 | 118.163 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_3` | 5.2.0 | 118.308 | 118.060 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_4` | 5.2.0 | 118.294 | 118.046 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `sptb_5` | 5.2.0 | 118.316 | 118.068 |
| `fully_quantized` | [x3][span-fully_quantized-x3] | `tail` | 5.2.0 | 8.536 | 8.206 |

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
time. Frame processing adds tile stitching, SDS transport, and display.

| Variant | Scale | Vela | Tile (s) | Ethos (ms) |
| --- | --- | --- | ---: | ---: |
| `fully_accurate` | x3 | 5.2.0 | 18.752 | 749.712 |
| `fully_accurate` | x2 | 5.2.0 | 18.744 | 745.763 |
| `lower_accuracy` | x2 | 5.2.0 | 18.711 | 717.164 |
| `lower_accuracy` | x3 | 5.2.0 | 18.716 | 719.839 |
| `fully_quantized` | x2 | 5.2.0 | 0.719 | 717.065 |
| `fully_quantized` | x3 | 5.2.0 | 0.720 | 717.662 |

## RGB errors

For each sampled output component, `x` is the input RGB component,
`yh` is the output of the original FP32 network on the host, and `yn`
is the output of the selected network on Ethos. Each input pixel supplies
`x` for its corresponding 2×2 or 3×3 output block in the same color channel.

Input RGB bytes are divided by 255, and outputs are clipped to [0, 1].
Each table entry is the maximum absolute difference over the first,
middle, and last RGB components of the same benchmark output tile.
[FP32 samples](model/benchmark_fp32_reference.json) · [Board benchmark records](model/benchmark.yml)

### Comparison with the host reference

| Network | Scale | Max `abs(yn - yh)` |
| --- | --- | ---: |
| `fully_accurate` | 2× | 0.00445 |
| `fully_accurate` | 3× | 0.00100 |
| `fully_quantized` | 2× | 0.02477 |
| `fully_quantized` | 3× | 0.03951 |
| `lower_accuracy` | 2× | 0.00508 |
| `lower_accuracy` | 3× | 0.00945 |

### Reproduction error

| Network | Scale | Ethos network, max `abs(yn - x)` | FP32 host, max `abs(yh - x)` |
| --- | --- | ---: | ---: |
| `fully_accurate` | 2× | 0.03983 | 0.03971 |
| `fully_accurate` | 3× | 0.01058 | 0.00980 |
| `fully_quantized` | 2× | 0.01630 | 0.03971 |
| `fully_quantized` | 3× | 0.03609 | 0.00980 |
| `lower_accuracy` | 2× | 0.03919 | 0.03971 |
| `lower_accuracy` | 3× | 0.00843 | 0.00980 |

Reproduction error measures how much the output changes the input color.
The FP32 host column repeats at each scale because the three variants
use the same input tile and host reference.
[Separate host holdout accuracy results](model/CONVERSION.md#integer-tile-interfaces-with-vela-52)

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
