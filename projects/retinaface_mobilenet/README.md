---
description: 320×320 RetinaFace MobileNetV1 0.25× face detection on DevKit-E8 with an MRAM model, live camera, and SDS.
category: image
---

# RetinaFace MobileNet

This project runs the pretrained RetinaFace MobileNetV1 0.25× detector at
320×320 on the Alif DevKit-E8 M55_HP and Ethos-U85-256. The default A8W8
ExecuTorch model has an INT8 input and is embedded in MRAM.
[Model source and checkpoint terms](model/NOTICE.md) · [Conversion and accuracy](model/CONVERSION.md)

## Demo

In CMSIS Solution, open `retinaface_mobilenet.csolution.yml`, select
`DevKit-E8@Demo`, and build and load the firmware. The selected graph
defines the input and displays face boxes over the image on the landscape LCD.

Generate the camera graph from the catalog root.

```powershell
.venv/Scripts/python.exe projects/retinaface_mobilenet/app.py --mode camera
```

Use `--mode sds` for replay or `--mode record` to capture from the camera
and record the model's RGB565 frames. Rebuild and load the Demo target after
changing the graph. [SDS fixture and replay instructions](test_data/README.md)

## Bare-metal camera inference

Select `DevKit-E8@Minimal` to build the camera-to-inference loop with the
same embedded model and RGB565 input preparation. It exposes the raw model
tensors through `retinaface_minimal_logits` and `retinaface_minimal_deltas`.
Each array is ordered by stride 8, 16, and 32. Each tensor view is valid
until the next `forward`.

Check `retinaface_minimal_status` and the capture and forward counters in
the debugger. A status of one indicates startup, zero means a forward
completed, and a negative value reports a startup, capture, or inference error.

## Release footprint

These DevKit-E8 images were linked with Arm Compiler 6, using the same default
A8W8 model. The camera demo includes RTX, CMSIS Stream, face-box decoding,
and LCD rendering. The bare-metal target runs VGA camera capture, the same
RGB565 letterbox and input conversion, and ExecuTorch `forward`. It exposes
the six raw output tensors.

### Code and model storage in MRAM

| Nonvolatile footprint | Camera demo | Bare-metal camera |
| --- | ---: | ---: |
| **Total MRAM load image** | **914,192 B** | **683,632 B** |

The nonvolatile load image contains the firmware and its embedded ExecuTorch
model. Executable code accounts for 381,502 B in the camera demo and
193,842 B in the bare-metal build. Both images contain the same 468,016 B
PTE, which includes 451,904 B of packed NPU weights and constants. The rest
of each image holds other read-only data and the initial values for writable
data.

### Volatile RAM excluding LCD double buffering

| Linked RAM | Camera demo | Bare-metal camera |
| --- | ---: | ---: |
| SRAM0 | 1,147,664 B | 942,784 B |
| SRAM1 for capture, preprocessing, and inference | 1,089,696 B | 1,126,400 B |
| DTCM | 338,288 B | 70,984 B |

Together these regions use **2,575,648 B** in the camera demo and
**2,140,168 B** in the bare-metal build. Both builds reserve **942,752 B of
inference working memory in SRAM0**. That comprises 819,952 B of Ethos-U
scratch for intermediate activations and 122,800 B of ExecuTorch planned
tensor storage. The six FP32 output tensors occupy 100,800 B within that
planned storage.

The model export uses `alloc_graph_input: false`, so the application passes
its own 307,200 B INT8 input tensor in SRAM1 to `forward`. Including this
input and the 8,192 B ExecuTorch method pool in DTCM, the dedicated inference
buffers total **1,258,144 B** before linker alignment and general runtime
overhead. These buffers are included in the RAM figures above.

SRAM0 also holds the camera demo's letterboxed image. SRAM1 holds the
camera capture and other image-processing buffers. DTCM holds runtime
state, heaps, and stacks. The bare-metal build reserves 16 KiB each for its
C heap and main stack.

The camera demo's front and back LCD buffers are excluded from these totals.
They occupy a separate 1,536,000 B in SRAM1 for two 800×480 RGB565 images.

### SRAM1 buffer breakdown

| Buffer counted above | Camera demo | Bare-metal camera |
| --- | ---: | ---: |
| VGA RGB565 camera capture, including demo metadata and alignment | 614,464 B | 614,400 B |
| 320×320 RGB565 letterbox image | 0 B | 204,800 B |
| 320×320×3 INT8 model input | 307,200 B | 307,200 B |
| Detection-box pool, including pool overhead and alignment | 168,032 B | 0 B |

The [bare-metal camera loop](minimal/main.cpp) captures into the VGA buffer,
rotates and letterboxes that frame into the square RGB565 buffer, then
converts it into the INT8 tensor passed to `forward`. The camera demo shares
its SRAM0 letterbox image between inference and rendering and keeps decoded
face boxes in SRAM1.

## Demo validation

The camera, SDS replay, and camera recording graph variants built with Arm
Compiler 6. The camera demo captured, inferred, and presented 74 frames in
the observed run, with zero frame drops, camera timeouts, or pipeline errors.
Two camera diagnostics occurred during initialization. The scene produced
zero detections. The isolated fixture benchmark verifies detection against
the FP32 reference.

The SDS firmware reached its USB host-wait state on the board. The local
120-frame fixture passed byte-for-byte verification. Live SDS replay and
recording transfers remain unverified.

The final Minimal image built and its footprint was verified from the
linked artifact. The debug probe failed during SWD connection before the
final image could be programmed. Live capture and inference on that image
remain unverified.

## Model variants

The selected model is shared by the Demo, Minimal, and Benchmark targets.
Select the A8W4 or A16W8 model using `lower_accuracy` or `fully_accurate`.
To restore the default, run the following command and rebuild.

```powershell
.venv/Scripts/python.exe projects/retinaface_mobilenet/model/select_variant.py fully_quantized
```

## Inference benchmark

Isolated `forward` medians on DevKit-E8 are from five calls after one warm-up.
Wall time includes the Ethos delegate and the output conversion. Preprocessing,
box decoding, camera capture and display are outside the timed interval.
All three variants matched the 16 FP32 reference faces on the benchmark frame.
[Benchmark records and raw evidence](model/benchmark.yml)

| Variant | PTE bytes | Wall time | Ethos time | Minimum matched box IoU |
| --- | ---: | ---: | ---: | ---: |
| A8W8, INT8 input | 468,016 | 4.973 ms | 4.111 ms | 0.910 |
| A8W4, INT8 input | 229,744 | 4.963 ms | 4.093 ms | 0.688 |
| A16W8, FP32 input | 475,168 | 27.643 ms | 8.018 ms | 0.984 |
