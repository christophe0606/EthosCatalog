---
category: vision
description: Standalone Rock Paper Scissors demo using the ModelNova Ethos-U85-256 PTE.
catalog: false
ci:
  mode: standalone_precompiled
  reason: The pinned ModelNova export is a precompiled Ethos-U85-256 PTE prepared locally. The upstream pre-Vela model and redistributable weights are unavailable.
---

# Rock Paper Scissors on DevKit-E8

This standalone demo uses the **ModelNova PTE precompiled for Ethos-U85-256**
with Vela's Shared SRAM and MRAM configuration. Use it on the Alif DevKit-E8
M55_HP with its Ethos-U85-256 NPU. The PTE contains a hardware-specific command
stream and requires a new export for a different Ethos target. This project
is excluded from the EthosCatalog model list, which lists pre-Vela networks.
[ModelNova conversion report](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/ML/ai_layer/model/REPORT.md)

Prepare the PTE before opening the solution. The script fetches the pinned
ModelNova C export, verifies the embedded program's SHA-256, and writes the
unchanged PTE bytes and their MRAM representation into the local AI layer.
For an offline build, pass `--source PATH` with the upstream `model_pte.h`
or its extracted PTE. The generated artifacts stay local because the
upstream export does not state separate redistribution terms for the weights.

```powershell
.venv/Scripts/python.exe projects/rock_paper_scissors/model/prepare_pte.py
```

Open `rock_paper_scissors.csolution.yml` in the existing CMSIS Solution
workspace. The two demo modes share `DevKit-E8@Demo` and the `generated/`
directory. Generating a mode replaces the previous demo graph.

| Target set | Graph mode | Behavior |
| --- | --- | --- |
| `DevKit-E8@Demo` | `playback` (default) | Replays RGB888 frames, displays the frame and predicted class with confidence on the landscape LCD, and records `ML_Out`. Flag F also records `ML_Result` and `ML_RawOutput`. |
| `DevKit-E8@Demo` | `recorder` | Classifies live camera frames and displays the class and confidence. When recording, it saves `Camera`, `ML_In` and `ML_Out`. Flag F adds `ML_Result` and `ML_RawOutput`. |
| `DevKit-E8@Benchmark` | | Measures `forward` and the exported quantization metadata accessors in isolation. |

From the repository root, run `python projects/rock_paper_scissors/app.py --mode playback`
or `python projects/rock_paper_scissors/app.py --mode recorder`, then build and
load `DevKit-E8@Demo`. Add `--graph-only` to update only the graph diagram.

Both graphs share the inference, display and three model-output recorder nodes.
They use the common CMSIS Stream image event throughout. Playback forwards
the ModelNova RGB888 frame. Recorder mode rotates the camera frame and records
the full RGB565 image. The shared `Rgb565CenterCrop` node resizes its centered
square to 224 × 224 RGB888. The inference node and the `ML_In` recorder receive
the same crop. The display pairs that RGB888
image with its classification, renders the overlay and requests the next frame.

## Play back a ModelNova recording

Pass your local ModelNova `AppKit-E8_USB/SDS_Recordings` and `RPS_cls_dataset`
directories to the preparation script. It requires Pillow and stages the
original `ML_In` and `ML_Out` recordings byte-for-byte in the ignored
`test_data/sds_run/` directory. It also wraps the three 224 × 224 RGB PNGs in
SDS records, with 25 frames at 120 ms intervals so each image is visible on
the LCD for about three seconds. [Pinned recordings](https://github.com/Arm-Examples/ModelNova/tree/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/SDS_Recordings)

```powershell
.venv/Scripts/python.exe projects/rock_paper_scissors/test_data/prepare_playback.py "path/to/SDS_Recordings" "path/to/RPS_cls_dataset"
```

Use `test_data/playback.sdsio.yml` in Arm SDS. Its playlist contains:

| Step | Input |
| --- | --- |
| Test 0 | `ML_In.0.sds` |
| Test 1 | `ML_In.rock.1.sds`, `ML_In.rock.2.sds`, then `ML_In.rock.3.sds` in one playback session |
| Test 2 | `Paper.png`, `Rock.png`, then `Scissors.png` in one playback session |

Select **Record extra outputs** (flag F, bit 5) before starting a playback
step to record the class metadata and raw logits alongside the scores. With
the standalone SDSIO Server, press **F** before **P**. The firmware consumes
flag F when it opens the streams. The recordings use the input timeslots and
the `.p.sds` suffix. The LCD follows the recorded timing with inter-frame
gaps capped at 250 ms.

```powershell
.venv/Scripts/python.exe "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py" --control projects/rock_paper_scissors/test_data/playback.sdsio.yml --playback --exit-after-playback --no-progress-info
```

For a repeatable flag F check, use `test_data/verify_playback.sdsio.yml` in the
same server command. It plays the original `ML_In.0.sds` twice and writes
captures to `test_data/sds_run/flag_validation/`. Start with that capture
directory empty. From the project's `test_data/` directory, run:

```powershell
python verify_sds.py playback sds_run/flag_validation sds_run/ML_In.0.sds --reference sds_run/ML_Out.0.sds
```

The verifier checks the timeslots, scores, optional stream selection, metadata
and raw tensor layout against the original recording.

## Record camera frames

Generate the `recorder` graph, build and load `DevKit-E8@Demo`, then use
`test_data/record.sdsio.yml` with SDSIO Server. Press **R** to start and **S**
to stop. The LCD shows live recognition even while recording is idle.
The `Camera` stream stores the complete 480 × 640 RGB565 image after a
90° clockwise rotation. The landscape LCD shows the square image used by the
classifier, with its predicted class and confidence. `ML_In` stores that
224 × 224 RGB888 crop in the same format as the ModelNova playback files.
Live captures go to `test_data/sds_record/`. Playback fixtures are read from
`test_data/sds_run/`, so capturing `ML_In.0.sds` leaves the fixture of the same
name intact.

Set **Record extra outputs** with **F** before **R** to include metadata and
raw logits alongside `ML_Out`. Camera and inference records use the original
camera capture timestamps in milliseconds. Starting a recording leaves the
source clock running. If USB cannot keep up, a sink drops records and
preserves the timestamps of those it writes.
From `test_data/`, use `python verify_sds.py camera sds_record/Camera.0.sds`
to check the camera records.

See [model notes](model/CONVERSION.md) for the pinned program identity,
quantization parameters and SDS payload formats. [DevKit-E8 validation](LIVE_VALIDATION.md)

## Benchmark the compiled program

Prepare the local benchmark header using the pinned
[`ML_In.rock.1.sds`](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/SDS_Recordings/ML_In.rock.1.sds)
and
[`ML_Out.rock.1.sds`](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/SDS_Recordings/ML_Out.rock.1.sds)
recordings. Run this from the repository root, substituting their local paths.

```powershell
.venv/Scripts/python.exe projects/rock_paper_scissors/model/make_benchmark_fixture.py ML_In.rock.1.sds ML_Out.rock.1.sds projects/rock_paper_scissors/ai_layer/benchmark_fixture.h
```

The benchmark verifies the relative int8 logits for two frames against the
archived probabilities and measures each exported method independently.
On the DevKit-E8, `forward` took a median of 4.812 ms per call, including
4.107 ms on the NPU. Both fixture frames matched the reference.
[Method records](model/benchmark.yml) · [Raw board measurements](model/evidence/board_fully_quantized.json)
