---
description: RetinaFace ResNet-50 face detection at 320×320 with live camera and SDS USB playback or recording on DevKit-E8.
category: image
---

# RetinaFace

The Alif DevKit-E8 M55_HP runs the Serengil RetinaFace ResNet-50 detector on
Ethos-U85-256. The model takes a 320×320 RGB image. The firmware decodes the
three feature-map scales, applies a 0.9 confidence threshold and 0.4 IoU NMS,
then overlays the face rectangles on the landscape LCD. The checkpoint is
available for noncommercial research. [Model provenance and license](model/NOTICE.md)

## Run the demo

Select `DevKit-E8@Demo` in CMSIS Developer Assistant to build and load
the demo. [Regenerate the graph](#regenerate-the-graph) before building to
switch between SDS playback, the MT9M114 camera, and live camera recording.
Program the selected PTE to OSPI before loading the firmware. All modes run the same model directly
from OSPI and validate its full CRC on startup. The programming handoff uses
`DevKit-E8@ProgramModel`. [OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)

For SDS playback, connect the MCU USB Device port. In the VS Code **SDS**
view, open [retinaface.sdsio.yml](test_data/retinaface.sdsio.yml), select
**Connect SDSIO Monitor**, then select **Play**. The configuration points
to the included 120-frame RGB565 recording in `test_data/sds_run`.
[Fixture source and verification](test_data/README.md)

```powershell
.venv/Scripts/python.exe "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py" --control projects/retinaface/test_data/retinaface.sdsio.yml --workdir projects/retinaface/test_data/sds_run --playback --exit-after-playback --no-progress-info
```

The demo uses A8W4 weights and takes INT8 RGB input. To change the active
model, select `fully_quantized` for A8W8 or `lower_accuracy` for the
float-input A8W4 baseline, then rebuild and program the selected PTE.
[Conversion and accuracy](model/CONVERSION.md)

```powershell
.venv/Scripts/python.exe projects/retinaface/model/select_variant.py lower_accuracy_int8
```

Camera mode rotates the sensor image 90° clockwise while downsampling
the full 640×480 RGB565 sensor view. It centers the upright 240×320 view
in the square model input with black columns on each side. The display
shows the same view used for inference. The 320-pixel image is centered on
the 800×480 landscape canvas. The shared `CameraCapture` node publishes an
RGB565 image event. When preprocessing finishes copying it into a pooled
letterbox image, the raw buffer's deleter hands it back to the camera worker
for the next snapshot. The single DMA buffer limits prefetch to one frame
ahead of inference and LCD updates.

SDS stores one complete image per record. The common `SdsPictureSource`
reads it directly into the picture pool and publishes a typed RGB565 event.
The display retains a reference through LCD release and then requests the
next picture. Both graph modes exchange pictures through events and reject
unexpected formats. The separate 256 KiB SDS receive ring can prefetch a
complete record while inference runs.
[SDS transport validation](LIVE_VALIDATION.md#full-frame-sds)

## Timing and memory

| Variant and PTE | Method | ExecuTorch wall | Ethos PMU | Faces matched / FP32 | Minimum IoU |
| --- | --- | ---: | ---: | ---: | ---: |
| A8W4 INT8 input [PTE](ai_layer/lower_accuracy_int8/model.pte) | `forward` | **212.43 ms** | 211.43 ms | 16 / 16 | 0.906 |
| A8W4 float input [PTE](ai_layer/lower_accuracy/model.pte) | `forward` | 243.40 ms | 211.43 ms | 16 / 16 | 0.906 |
| A8W8 [PTE](ai_layer/fully_quantized/model.pte) | `forward` | 368.30 ms | 336.33 ms | 16 / 16 | 0.946 |
| A16W8 [PTE](ai_layer/fully_accurate/model.pte) | `forward` | SRAM capacity limit | — | — | — |

Timings are medians of five isolated calls after warm-up in Release. Ethos
time is included in ExecuTorch wall time. The isolated input was dense SDS
frame 0. Accuracy is the count of boxes matched to the float checkpoint
and the lowest matched IoU on that frame. The A16W8 export requires about
13.9 MB of delegate scratch. [Benchmark records](model/benchmark.yml) · [Conversion and held-out accuracy](model/CONVERSION.md)

| Mode | PTE input | Completed frames | Elapsed time | Mean time per displayed frame | End-to-end FPS |
| --- | --- | ---: | ---: | ---: | ---: |
| SDS (default, full-frame records) | INT8 | 120 | 29.275 s | 243.96 ms | **4.10** |
| Camera | INT8 | 114 | 33.426 s | 293.21 ms | **3.41** |
| SDS strip-record baseline | FP32 | 120 | 33.303 s | 277.53 ms | 3.60 |
| Camera baseline | FP32 | 117 | 38.102 s | 325.66 ms | 3.07 |

The INT8 SDS run completed all 120 frame timestamps with zero drops. The
final image had 15 detected faces and the peak was 16. A framebuffer read
verified the image and a red pixel at the transformed corner of a detected
box. The highest measured forward time fell from 244.81 ms to 212.52 ms.
[Full-frame INT8 SDS evidence](model/evidence/board_lower_accuracy_int8_sds_full_frame.json)
· [INT8 strip-record baseline](model/evidence/board_lower_accuracy_int8_sds.json)
· [Float-input SDS baseline](model/evidence/board_lower_accuracy_sds.json)

The camera timing runs predate the orientation correction. The INT8 camera
run reported zero capture errors and timeouts. The live scene produced zero
detections. During the FP32-input baseline validation,
a separate 12-face RGB565 fixture verified the camera letterbox and LCD
overlay. Both camera measurements used the centered 320-pixel preview.
[INT8 camera evidence](model/evidence/board_lower_accuracy_int8_camera.json)
· [Float-input camera baseline and overlay check](model/evidence/board_lower_accuracy_camera.json)

### Frame-rate bottlenecks

**Inference is the largest cost in both modes.** The isolated A8W4
forward takes 212.43 ms, including 211.43 ms inside the Ethos delegate.
Preprocessing now converts RGB565 directly to INT8, saving about 31 ms
per forward while preserving the delegate and its timing.
[Isolated INT8 benchmark](model/evidence/board_lower_accuracy_int8.json)

| Approximate contribution per displayed frame | SDS | Camera |
| --- | ---: | ---: |
| Ethos delegate, measured in the isolated forward | 211.43 ms (87%) | 211.43 ms (72%) |
| Rest of the isolated forward | 1.00 ms | 1.00 ms |
| Frame interval left after subtracting the isolated forward | 31.53 ms (13%) | 80.78 ms (28%) |

The table uses the isolated median as a proxy for per-frame inference. The
longest observed forward in the demos was 212.52 ms in SDS and 212.47 ms
in camera mode. The residual includes exposed input waits, RGB conversion
and camera letterboxing, box decoding, and LCD rendering and release.
Acquisition overlaps inference. Individual capture and LCD timings would
require separate measurements. With the earlier float-input pipeline,
prefetch cut the mean interval by about 42 ms in SDS and 80 ms in camera mode.
[Board validation](LIVE_VALIDATION.md)

**The delegate spends time on both convolution and memory traffic.** The
dense 320×320 graph requires 12.55 GMAC per frame. At 400 MHz and 256 MACs
per cycle, arithmetic alone needs at least 123 ms, which caps the dense
graph at about 8.2 FPS even at peak throughput. For A8W4, Vela models
175.60 ms of NPU compute cycles and 116.95 ms of OSPI access cycles, with
overlap in its 223.42 ms schedule estimate. The 211.43 ms board PMU result
covers the delegate interval as a whole. Vela estimates 10.65 MB of OSPI
traffic per A8W4 forward versus 28.40 MB for A8W8. On the board, A8W4 cut
delegate time by 124.90 ms. This quantization change affects the compute
schedule as well as traffic, so the measured gain cannot be assigned
entirely to OSPI.
[Board benchmark](model/evidence/board_lower_accuracy.json)
· [A8W4 Vela report](model/evidence/vela_lower_accuracy.csv)
· [A8W8 Vela report](model/evidence/vela_fully_quantized.csv)

Dedicated SRAM took 244.44 ms against 243.40 ms for Shared SRAM in a
same-firmware comparison using the float-input A8W4 model. The demo keeps
Shared SRAM. [Memory-mode comparison](model/CONVERSION.md#dedicated-sram-trial)

The 2:4 pruning probe enabled sparse execution in Vela. The sparse OSPI
variants both exceeded 100 ms per inference before capture and display.
The faster sparse variant also lost most dense test faces. The release
uses the original dense graph with an INT8 input. The 10 FPS stretch target
corresponds to 100 ms for the entire frame.
[Sparsity measurements](model/SPARSITY.md)

Inspect `retinaface_stats` for live counters and `retinaface_last_playback_stats`
for the retained SDS result, including completed display frames, face detections,
and the maximum duration of inference and complete frames.
Calculate playback FPS as `presented * tick_hz / (last_present_tick - first_capture_tick)`.
Convert maximum durations to seconds using `timer_hz`. A displayed frame
counts after the LCD release fence. SDS counts missing timestamps
separately from frames over the 100 ms threshold.

## Regenerate the graph

The project builds the graph in `generated/`. Run the command for your
input source when switching modes or changing node interfaces or topology.
Each command replaces the graph in that directory and selects the matching
hardware setup for the next build of `DevKit-E8@Demo`. SDS is the
default if you omit `--mode`.

```powershell
# SDS playback
.venv/Scripts/python.exe projects/retinaface/app.py --mode sds

# Live camera
.venv/Scripts/python.exe projects/retinaface/app.py --mode camera

# Live camera with SDS recording
.venv/Scripts/python.exe projects/retinaface/app.py --mode record
```

In `record` mode the camera, inference, and display start at boot. Open
[retinaface-record.sdsio.yml](test_data/retinaface-record.sdsio.yml) in the VS Code
SDS view, connect the monitor, and select **Record** and **Stop**. You can
repeat those steps while the demo runs. Each SDS record contains the 320×320
RGB565 image delivered to the inference node, before model-specific tensor
conversion. Timeslots are relative to the start of each capture session. If
the USB writer falls behind, the sink skips the affected frames and preserves
the timestamp gaps.
