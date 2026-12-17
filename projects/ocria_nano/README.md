---
description: OCRia-nano text-line detection and Latin recognition on DevKit-E8 with SDS playback, LCD overlays, and recordings of annotated images and UTF-8 text. <a href="projects/ocria_nano/README.md#model-license">Model license</a>
category: image
catalog: true
---

# OCRia-nano on DevKit-E8

This port evaluates the OCRia-nano v1.5.2 line detector and Latin recognizer on
Ethos-U85. The demo replays raw pixels from a host PNG through SDS,
overlays detected text-line boxes on the landscape LCD, and records the
annotated image and recognized UTF-8 text through SDS. The host decodes the
PNG and streams its pixels. The tools use the OCRia-nano model files directly.

## Model license

The upstream weights, character sets, configuration, and derivatives are subject
to the [OCRia-nano Model License](https://huggingface.co/llamaindex/OCRia-nano/blob/10a92129ae8185c0b46404e72b6130b127465824/LICENSE).
It permits evaluation and benchmarking subject to its terms, and places limits
on commercial and competing uses. The ONNX inputs, accompanying licensed assets,
and resulting model binaries are local evaluation artifacts. The upstream
release used for this port is [v1.5.2](https://huggingface.co/llamaindex/OCRia-nano/tree/10a92129ae8185c0b46404e72b6130b127465824).

## Port status

All three variants compile for the [direct-OSPI configuration](../../documentation/ospi-in-place-inference.md)
with Vela 5.2. Each exports `detect` and `recognize`, with one Ethos-U85
delegate invocation per method. The default `fully_quantized` variant uses
A8W8 for both methods. The higher-accuracy variant uses an A16W8 recognizer
and A8W8 detector to keep the detector's scratch within one SRAM bank. The
smaller variant uses A8W4. All three matched the six ONNX holdout text strings
before Vela. See the [conversion issues](model/CONVERSION_ISSUES.md) for the
quantization and SRAM constraints. All three variants have DevKit-E8 method
measurements.

## Independent method benchmark

`DevKit-E8@Benchmark` uses AC6 with `-O3 -ffast-math`. ExecuTorch wall time
covers one warmed invocation, including CPU operators and the Ethos delegate.
Ethos time covers the PMU cycles of that delegate and is part of the wall
time. Both times are recorded as medians in milliseconds. The detector
receives a 320 × 320 RGB565 page. The recognizer receives three fixed crops
from the direct ONNX reference. Packing, decoding and UART output happen
outside the measured calls.

| Variant | PTE relative to this project | Method | ExecuTorch (ms) | Ethos (ms) | Target agreement with ONNX | Holdout agreement with ONNX |
| --- | --- | --- | ---: | ---: | --- | --- |
| A8W8 | `ai_layer/fully_quantized/model.pte` | `detect` | 49.264 | 24.943 | 97.72% mask IoU, 100% minimum box IoU | 89.54% minimum mask IoU |
| A8W8 | `ai_layer/fully_quantized/model.pte` | `recognize` | 275.169 | 273.147 | 9/9 exact strings | 6/6 exact strings |
| A8W8 / A16W8 | `ai_layer/fully_accurate/model.pte` | `detect` | 49.266 | 24.944 | 97.72% mask IoU, 100% minimum box IoU | 89.54% minimum mask IoU |
| A8W8 / A16W8 | `ai_layer/fully_accurate/model.pte` | `recognize` | 413.428 | 411.365 | 9/9 exact strings | 6/6 exact strings |
| A8W4, OSPI | `ai_layer/lower_accuracy/model.pte` | `detect` | 41.732 | 17.410 | 83.22% mask IoU, 71.93% minimum box IoU | 75.28% minimum mask IoU |
| A8W4, OSPI | `ai_layer/lower_accuracy/model.pte` | `recognize` | 121.875 | 119.853 | 9/9 exact strings | 6/6 exact strings |
| A8W4, MRAM | `ai_layer/lower_accuracy/model.pte` | `detect` | 35.664 | 11.532 | 83.22% mask IoU, 71.93% minimum box IoU | 75.28% minimum mask IoU |
| A8W4, MRAM | `ai_layer/lower_accuracy/model.pte` | `recognize` | 9.451 | 7.625 | 9/9 exact strings | 6/6 exact strings |

Holdout agreement uses six fixtures before Vela lowering. Direct ONNX has
100% mask and box IoU against itself at the 0.55 threshold and reads all six
holdout strings. It also reads the three board fixture strings. The target
recognition count includes three invocations per crop. The upstream
document-level metrics use a different workload. [Measured records](model/benchmark.yml)

The measured firmware uses Arm Compiler 6.24 and ExecuTorch 1.6.0. The PTEs use
Vela 5.2.0 with `Ethos_U85_SRAM_OSPI`, `Shared_Sram`, and an Ethos-U85-256.
The UART records report a 400 MHz timer and NPU clock. The OCRia DevKit-E8
BSP configuration sets the OSPI clock to 100 MHz.
The A8W4 MRAM benchmark ran the same PTE bytes from on-chip MRAM, with the
same Vela settings and fixture results. SRAM0 still holds the NPU scratch.

## Prepare the model

Run these commands from the repository root after setting up the catalog
Python environment. They verify the pinned upstream downloads, generate the
licensed character table in the ignored project `model/cache/assets` directory, and build
the default model layer. Use `fully_accurate` or `lower_accuracy` in the last
command to build the other variants for comparison. The generated PT2 graphs
and safetensors reside in the ignored `model/cache/` directory and persist
across firmware rebuilds. The calibration and benchmark PNG scripts use
Arial Regular, resolved as `arial.ttf` by Pillow, to match the measured port.

```powershell
uv pip install --python .venv/Scripts/python.exe --target projects/ocria_nano/out/host-deps --no-deps onnx==1.20.1 onnxruntime==1.24.4
$env:PYTHONPATH = 'projects/ocria_nano/out/host-deps'
$env:PATH = (Resolve-Path .venv/Scripts).Path + ';' + $env:PATH
.venv/Scripts/python.exe projects/ocria_nano/model/fetch_assets.py
.venv/Scripts/python.exe projects/ocria_nano/model/quantize.py fully_quantized --active
```

For a fresh checkout that will build `DevKit-E8@Benchmark`, generate the
local benchmark header using the same host environment.

```powershell
.venv/Scripts/python.exe projects/ocria_nano/model/validate_fixture.py
.venv/Scripts/python.exe projects/ocria_nano/model/make_benchmark_fixture.py
```

## Host playback fixture

Run the fixture tool from the repository root with the project Python
environment. It generates 800 × 480 landscape PNGs and matching little-endian
RGB565 recordings. The generator uses Arial, Times New Roman, and Consolas
with regular, bold, italic, and bold italic text from 22 to 55 px. Pillow
looks up the font files on the host. Use `--font-dir` to specify their
directory when they are outside the font search path.

```powershell
python projects/ocria_nano/test_data/sds_demo.py prepare
```

| SDS replay step | Pattern |
| --- | --- |
| OCR example image | Three Arial lines in bold, regular, and italic |
| Serif typography | Times New Roman, including an accented line |
| Monospaced text | Four lines of Consolas in regular and bold |
| Mixed styles and edge placement | Three font families, a line crossing tile boundaries, and small text near the bottom |
| Dense text frame | Twelve lines with mixed weights and styles |
| Blank frame | One white frame |
| Multi-frame throughput sequence | Eight text frames with 333 ms timeslot increments |
| Dense multi-frame throughput sequence | Twelve frames, each with twelve lines |

The generator saves the reference text and timestamps in
`test_data/out/expected_text.json`. Pass `--image path/to/image.png` to replace
the example step with a custom image. The host fits it into 800 × 480 with
white padding and preserves its aspect ratio.

The [SDSIO playlist](test_data/ocria.sdsio.yml) plays `OCRia_In` and records
`OCRia_Annotated` and `OCRia_Text`. For a pattern with multiple images, give
each image a strictly increasing timeslot in milliseconds.

Both throughput steps set SDS user flag bit 0. Fast mode fits the page into
one 320 × 192 detector input inside a 320 × 320 tensor. The other steps clear
the flag to use six overlapping native-scale tiles and stitch their masks.
Both modes extract the recognition crops from the original 800 × 480 pixels.
Small text can lose detail in fast mode.

## Build and run the demo

Generate the CMSIS Stream graph from the repository root with
`python projects/ocria_nano/app.py` or from this project directory with
`python app.py`. The [graph](generated/app.png) shows the CPU processing stages
and the two methods in the shared PTE.

For the full-frame demo, generate the A8W4 model layer and select its MRAM
binding. The firmware image includes the model. Build `DevKit-E8@MRAM_Release`
with CMSIS.

```powershell
python projects/ocria_nano/model/quantize.py lower_accuracy
python projects/ocria_nano/model/select_benchmark_pte.py lower_accuracy --mram
```

Use the CMSIS flash programmer with the generated `MRAM_Release` run manifest.
The verified configuration uses the Ensemble 2.2.1 flash algorithm and CMSIS
Debugger's pyOCD 0.47 with default sector programming and `keep_unwritten=false`.
Check that the manifest selects the M55_HP image and that the HEX has firmware
data within `[0x80200000, 0x80300000)` and the model within
`[0x80300000, 0x80580000)`. The programmed model starts at `0x80300000` and
matches the selected PTE byte for byte. Start the Release target after programming.

To run the A8W8 model from OSPI, select it with
`python projects/ocria_nano/model/select_benchmark_pte.py fully_quantized`
from the repository root. Build `DevKit-E8@OSPI_Release` with CMSIS. The same
graph and firmware support `fully_accurate` and `lower_accuracy` through the
same selector, followed by a matching build and model program. Follow the
[direct OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)
for the selected PTE before starting Release. Startup checks the complete
model CRC. The independent method benchmarks use `DevKit-E8@Benchmark` and
`DevKit-E8@Benchmark_MRAM`.

Connect the board's SoC USB port (J2). In the existing VS Code workspace, open the
Arm SDS view and select **SDS Tools: Start Playback**, then **OCR example image**.
The workspace setting `cmsis-sds.sdsio.configFile` selects
`projects/ocria_nano/test_data/ocria.sdsio.yml`. The playlist writes both
captures under `projects/ocria_nano/test_data/out/`. In the SDS view, choose
**Open Media Viewer** on the annotated output, such as `OCRia_Annotated.0.p.sds`
from the OCR example step. Its [image metadata](test_data/OCRia_Annotated.sds.yml)
describes 800 × 480 landscape RGB565 pixels with a 1,600-byte row stride.
The recording contains the same pixels and red boxes as the LCD, in landscape
orientation. Both outputs preserve the input timeslot.

For **Dense multi-frame throughput sequence**, open `OCRia_In.dense-burst.0.sds`
and `OCRia_Annotated.dense-burst.0.p.sds` with **Open Media Viewer** from their
stream groups in the SDS view. The named label distinguishes this replay from
the example. The final numeric segment lets the extension find each stream's
metadata, and `.p.sds` marks the playback recording.

The [output metadata](test_data/OCRia_Text.sds.yml) describes one SDS block per
input image. The block contains all recognized lines as UTF-8 bytes, in
reading order, with LF separators. All bytes share the input image timeslot,
so the metadata specifies the 1 kHz timestamp clock. Arm SDS Viewer 1.0.0
requires a sample rate in its metadata schema and cannot display this
variable-length byte collection as text.

To print the captured text from the repository root, pass the SDS file to
the standalone viewer.

```powershell
python projects/ocria_nano/test_data/view_sds_text.py projects/ocria_nano/test_data/out/OCRia_Text.0.p.sds
```

The ARM SDS 3.1.0 server can also play the example from the repository root.
The server uses the `pyserial`, `libusb1`, `ifaddr`, and `pyyaml` packages.

```powershell
.venv/Scripts/python.exe "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py" --control projects/ocria_nano/test_data/ocria.sdsio.yml --playback 0 --exit-after-playback --no-progress-info
```

The server's `--exit-after-playback` option ends the target demo after capture.
Restart the selected Release target before starting a new session after that command.

The display presents the page and its detected line boxes in landscape.
`OCRia_Text` records one UTF-8 page per input timestamp, with LF-delimited
lines in reading order and a single LF for a page with no detected lines.
The page is bounded to 16 detections. The next read follows LCD presentation
and acceptance of both SDS records. EOF parks the graph and flushes both
recorders before the next pattern. If a malformed frame or lost USB connection
ends the application, reconnect the host and restart the firmware before replaying.

## Full-frame replay on DevKit-E8

`MRAM_Release` replayed 40 inputs in the verification suite and returned 40
annotated images and 40 UTF-8 records at the original timeslots. A separate
64-frame dense replay also returned every image and text record. The image
captures preserved every input pixel outside the red box outlines. The blank
frame kept its original pixels and returned one LF. The input stream without a frame
produced no records. One 32 KiB method pool and a shared stateless activation
arena leave room for the two full-image SDS rings in SRAM0. The USB
configuration uses 64 KiB transfers.

| Replay pattern | Detector | Pages × lines | First result | Sustained pages/s | Whole pattern pages/s |
| --- | --- | ---: | ---: | ---: | ---: |
| Mixed typography burst | Fast | 8 × 3–4 | 1.55 s | 6.84 | 3.07 |
| Dense text burst | Fast | 12 × 12 | 1.59 s | 3.42 | 2.48 |
| Extended dense replay | Fast | 64 × 12 | 1.59 s | 3.42 | 3.19 |
| Mixed typography burst | Detail | 8 × 3–4 | 1.70 s | 2.95 | 1.95 |

The sustained rate uses the spacing between the first and last LCD
presentations with both SDS records accepted. Whole-pattern rates include
SDS opening, first input, final drain and close. In an earlier run the same
mixed burst sustained 4.18 pages/s and the 12-frame dense burst sustained
3.42 pages/s. Short tests are sensitive to USB and host scheduling delays.

Detail mode read all 28 lines of the mixed burst exactly and all 12 dense
lines after normalizing repeated spaces. Fast mode returned all expected
lines and read 22 of 28 mixed-burst lines exactly, with errors such as `Café`
becoming `Cafe` and `Raw` becoming `Ra`. It matched 10 of 12 lines per dense
frame after normalizing repeated spaces.
