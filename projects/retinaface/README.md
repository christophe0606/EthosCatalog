---
description: RetinaFace ResNet-50 face detection at 320×320 with SDS USB replay and a live camera on DevKit-E8.
category: image
---

# RetinaFace

The Alif DevKit-E8 M55_HP runs the Serengil RetinaFace ResNet-50 detector on
Ethos-U85-256. The model takes a 320×320 RGB image. The firmware decodes the
three feature-map scales, applies a 0.9 confidence threshold and 0.4 IoU NMS,
then overlays the face rectangles on the landscape LCD. The checkpoint is
available for noncommercial research. [Model provenance and license](model/NOTICE.md)

## Run the demo

Build and load using CMSIS Developer Assistant. Select
`DevKit-E8@RetinaFace_Demo` for the default SDS playback or
`DevKit-E8@RetinaFace_Camera` for the MT9M114 camera. Program the selected PTE
to OSPI before loading either mode. Both modes run the same model directly
from OSPI and validate its full CRC on startup. The programming handoff uses
`DevKit-E8@RetinaFace_ProgramModel`. [OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)

For SDS playback, connect the MCU USB Device port. The host sends a sequence
of RGB565 images with 16 faces per frame. Run the ARM SDS 3.1.0 server using
the fixture and control file below. [Fixture source and verification](test_data/README.md)

```powershell
.venv/Scripts/python.exe projects/retinaface/test_data/sds_demo.py prepare --workdir tmp/retinaface/sds
.venv/Scripts/python.exe "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py" --control projects/retinaface/test_data/retinaface.sdsio.yml --workdir tmp/retinaface/sds --playback --exit-after-playback --no-progress-info
```

The demo ships with A8W4 weights. To change the active model, select
`fully_quantized` for A8W8 or `lower_accuracy` for A8W4, then rebuild and
repeat the OSPI programming procedure. [Conversion and accuracy](model/CONVERSION.md)

```powershell
.venv/Scripts/python.exe projects/retinaface/model/select_variant.py lower_accuracy
```

Camera mode downsamples the full 640×480 RGB565 sensor view to 320×240 and
letterboxes it in the square model input. The display shows the same view
used for inference. The 320-pixel image is centered on the 800×480 landscape
canvas. The camera worker starts the next snapshot after the graph has
copied the current raw image into its letterbox buffer. A single DMA buffer
bounds acquisition to one frame ahead of inference and LCD updates. SDS
uses a 256 KiB receive ring so USB can prefetch a full frame during inference.

## Timing and memory

| Variant and PTE | Method | ExecuTorch wall | Ethos PMU | Faces matched / FP32 | Minimum IoU |
| --- | --- | ---: | ---: | ---: | ---: |
| A8W4 [PTE](ai_layer/lower_accuracy/model.pte) | `forward` | 243.40 ms | 211.43 ms | 16 / 16 | 0.906 |
| A8W8 [PTE](ai_layer/fully_quantized/model.pte) | `forward` | 368.30 ms | 336.33 ms | 16 / 16 | 0.946 |
| A16W8 [PTE](ai_layer/fully_accurate/model.pte) | `forward` | SRAM capacity limit | — | — | — |

Timings are medians of five isolated calls after warm-up in Release. Ethos
time is included in ExecuTorch wall time. The isolated input was dense SDS
frame 0. Accuracy is the count of boxes matched to the float checkpoint
and the lowest matched IoU on that frame. The A16W8 export requires about
13.9 MB of delegate scratch. [Benchmark records](model/benchmark.yml) · [Conversion and held-out accuracy](model/CONVERSION.md)

| Mode | Completed frames | Elapsed time | Mean time per displayed frame | End-to-end FPS |
| --- | ---: | ---: | ---: | ---: |
| SDS (default) | 120 | 33.303 s | 277.53 ms | **3.60** |
| Camera | 117 | 38.102 s | 325.66 ms | **3.07** |

The SDS run completed all 120 frame timestamps with zero drops. The final
image had 15 detected faces and the peak was 16. A framebuffer read verified
the image and a red pixel at the transformed corner of a detected box.
[SDS evidence](model/evidence/board_lower_accuracy_sds.json)

The camera run reported two MIPI events during initialization, zero MIPI
events during capture and zero capture timeouts. Sampled optical pixels were
black. In a separate test, a 12-face RGB565 fixture passed through the camera
letterbox and produced 12 boxes. The LCD framebuffer held the expected
picture and a red detected-box corner. The board tests used the centered
320-pixel preview to limit display work.
[Camera evidence](model/evidence/board_lower_accuracy_camera.json)

### Frame-rate bottlenecks

**Inference is the largest cost in both modes.** The isolated A8W4 forward
takes 243.40 ms, equivalent to 4.11 forwards per second. The Ethos PMU
accounts for 211.43 ms of that call, about 87%. The remaining 31.97 ms is
wall time outside the PMU interval during the same forward call, including
CPU-side execution and delegate overhead.

| Approximate contribution per displayed frame | SDS | Camera |
| --- | ---: | ---: |
| Ethos delegate, measured in the isolated forward | 211.43 ms (76%) | 211.43 ms (65%) |
| Rest of the isolated forward | 31.97 ms (12%) | 31.97 ms (10%) |
| Frame interval left after subtracting the isolated forward | 34.12 ms (12%) | 82.26 ms (25%) |

The table uses the isolated median as a proxy for per-frame inference. The
longest observed forward in the demos was 244.81 ms in SDS and 246.21 ms
in camera mode. The residual includes exposed input waits, RGB conversion
and camera letterboxing, box decoding, and LCD rendering and release.
Acquisition overlaps inference. Individual capture and LCD timings would
require separate measurements. With prefetch, the observed frame interval
fell by about 42 ms in SDS and 80 ms in camera mode.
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

The 2:4 pruning probe enabled sparse execution in Vela. The sparse OSPI
variants both exceeded 100 ms per inference before capture and display.
The faster sparse variant also lost most dense test faces. The release
baseline uses the original dense graph at the measured 3.60 FPS in SDS
and 3.07 FPS in camera mode. The 10 FPS stretch target corresponds to
100 ms for the entire frame.
[Sparsity measurements](model/SPARSITY.md)

Inspect `retinaface_stats` for live counters and `retinaface_last_playback_stats`
for the retained SDS result, including completed display frames, face detections,
and the maximum duration of inference and complete frames.
Calculate playback FPS as `presented * tick_hz / (last_present_tick - first_capture_tick)`.
Convert maximum durations to seconds using `timer_hz`. A displayed frame
counts after the LCD release fence. SDS counts missing timestamps
separately from frames over the 100 ms threshold.

Regenerate the graph after changing the node interfaces or topology.

```powershell
.venv/Scripts/python.exe projects/retinaface/app.py
```
