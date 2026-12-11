# Build and use Ethos Catalog

This guide covers setup, model preparation, building and adding projects. Browse
available demos and their benchmarks in the [project catalog](../README.md).
The demo solutions target the Alif DevKit-E8 Cortex-M55 HP core and
Ethos-U85 NPU with 256 MACs.

Run terminal commands from the repository root unless stated otherwise. File
paths in this guide are also relative to that root.

- [Set up the tools](#set-up-the-tools)
- [Select a project and prepare its network](#select-a-project-and-prepare-its-network)
- [Flash and run](#flash-and-run)
- [Add another project](#add-another-project)
- [Project catalog](#project-catalog)
- [Benchmark records](#benchmark-records)
- [Validation checks](#validation-checks)

Changed projects are checked automatically on pushes and pull requests. See
[GitHub CI validation](ci.md) for build order, required project files and
downloadable error reports.

For models that must remain in external flash, use the reusable
[direct OSPI inference configuration](ospi-in-place-inference.md). It records
the NPU routing, startup/MPU policy, programming sequence and verification used
by the working template and handwriting projects.

## Set up the tools

1. Open the repository root in VS Code. Install the CMSIS Solution extension,
   Arm Environment Manager and uv. Use the extensions to install the packs and
   tools specified by the demo's `projects/<project>/<project>.csolution.yml`.
2. Initialize the third-party submodules:

   ```sh
   git submodule update --init --recursive
   ```

   `thirdparty/c_mcp` and `thirdparty/CMSIS-Stream` track their upstream
   repositories. Each demo solution uses the local CMSIS Stream pack through its
   `path` entry.
3. Create a Python 3.13 environment and install its dependencies:

   ```powershell
   uv venv --python 3.13
   uv run setup_venv.py --uv --python 3.13
   ```

   The Python exporter and C++ runtime must use matching ExecuTorch versions;
   the demo solutions specify 1.6.0. The setup script installs `requirements.txt`,
   installs `requirements-arm-tosa.txt` with `--no-deps`, and checks the Arm
   quantizer import. `setup_venv.ps1` runs the same script; on Linux or macOS,
   you can use `./setup_venv.sh --uv --python 3.13`.

## Select a project and prepare its network

### Choose the application

In the CMSIS Solution extension, activate
`projects/<project>/<project>.csolution.yml` and select one of its target sets.
The solution determines the demo and the target set determines the build to
load on the board. A demo can expose additional target sets for SRAM, benchmarks,
or other variants.

| VS Code target set | Project/build context | Purpose |
| --- | --- | --- |
| `DevKit-E8@Debug` | `template_mram.Debug` | Microphone spectrum demo with an embedded MRAM model |
| `DevKit-E8@Release` | `template_mram.Release` | MRAM demo with optimization enabled |
| `DevKit-E8@OSPI_Debug` | `template_ospi.Debug` | Microphone spectrum demo with a model in OSPI flash |
| `DevKit-E8@OSPI_Release` | `template_ospi.Release` | OSPI demo with optimization enabled |
| `DevKit-E8@ProgramModel` | `template_ospi.ProgramModel` | Prepare OSPI for programming, without inference |
| `DevKit-E8@Debug` | `kws_micronet_l.Debug` | Live MicroNet Large keyword-spotting demo |
| `DevKit-E8@Release` | `kws_micronet_l.Release` | Keyword-spotting demo with optimization enabled |
| `DevKit-E8@Debug` | `silero_vad.Debug` | Live microphone voice-activity detection with a fading LCD message |
| `DevKit-E8@Release` | `silero_vad.Release` | Voice-activity demo with optimization enabled |

See the [MRAM template](../projects/template_mram/README.md),
[OSPI template](../projects/template_ospi/README.md),
[keyword-spotting project](../projects/kws_micronet_l/README.md), and
[Silero VAD project](../projects/silero_vad/README.md) for application
behavior and validation details.

The shared Python scripts use the active solution saved in `.vscode/cmsis.json`.
For command-line or CI use, pass the solution or project explicitly:

```powershell
uv run scripts/create_ai_layer.py --project template_mram
uv run scripts/create_ai_layer.py --solution projects/template_mram/template_mram.csolution.yml
```

`--project` accepts a project name or a cproject path. Both options also work
with `scripts/create_model_flash.py`. The application run manifest is generated
at `out/<project>+DevKit-E8.cbuild-run.yml` for the selected target set. Firmware
outputs are in `out/<project>/DevKit-E8/<build-type>/`.

### Review the network settings

Each project owns a `model/network.yml`. Its file paths are relative to the
project directory, one level above `model/`.

| Setting | Purpose |
| --- | --- |
| `variant` | Configured network version: `fully_accurate`, `fully_quantized`, or `lower_accuracy` |
| `model` | Model source |
| `quantize` | Project-specific quantization or import script |
| `quantization.type` | `post_training_quantization` in current projects; the schema also recognizes `quantization_aware_training` |
| `quantization.quantization` | Calibration provenance: `full`, `partial`, `synthetic`, or `already` |
| `quantization.error` | Network-dependent error or quality measurements of any structure; `null` if unavailable |
| `safetensors` and `graph` | Cached quantized tensors and companion `.pt2` graph |
| `methods` | Alternative to `safetensors`/`graph`: named method caches compiled into one PTE |
| `extract_delegate_segments` | Optional boolean, default `false`: store delegate payloads as separately loadable segments in the same PTE |
| `assets` | Optional OSPI binaries with project-relative `file` and integer `address`; bounded, nonoverlapping and hash checked |
| `flash_ospi` | Whether to program the model separately in OSPI flash |
| `vela` | Recorded Vela settings for the generated or archived PTE |
| `quantized_inputs` | Optional forward input indices supplied as quantized tensors. The PTE exposes their quantization parameters as configuration values. |

OSPI projects also define `ospi.address` and `ospi.size` for their reserved model
partition. Vela settings come from the project configuration; changing a CMSIS
build context does not automatically override them.

For a model with several entry points, replace the top-level `graph` and
`safetensors` fields with a `methods` mapping. Each method supplies its own
`graph` and `safetensors` paths. Methods require Ethos delegation unless they
explicitly set `delegate: false`, for example for a CPU token embedding lookup.
The exporter combines all methods into one PTE and flash preparation checks
every method's cache hashes.

Set `extract_delegate_segments: true` only when the application's DataLoader
needs separate backend payload loads, for example to retain repeated weights
in SRAM. This changes model serialization and requires AI-layer regeneration
and programming of the resulting PTE. It does not itself copy weights or select
a cache policy. The project must establish staging buffer lifetimes, alignment,
NPU access and output/timing checks. Existing configurations keep inline storage.

Use `full` for all original-source test patterns, `partial` for a subset,
`synthetic` for generated calibration data, and `already` for an imported
quantized network. Choose error metrics that suit the network: absolute error,
recognition percentage, a confusion matrix, perplexity, or future measurements.
The schema imposes no type, structure, metric names, units or ranges on `error`.
Use descriptive metric names and include units, reference and evaluation inputs
in the value or YAML comments. For an already quantized network, report a
comparison against float only if it was supplied by the original source;
otherwise leave that comparison unavailable. Use `null` when no measurements are
available. A comparison against another quantized implementation is not a float
comparison.

Check the configuration against the shared [network schema](../schema/README.md#network-configuration):

```powershell
uv run scripts/validate_networks.py projects/kws_micronet_l/model/network.yml
```

Omit the file argument to validate every project's network configuration. The
command exits nonzero if any file fails, so it can also be used in CI.

### Generate the AI layer

See [project-local layer validation](ai-layer-validation.md) for the regeneration,
build and board checks covering this layout.

Define `mlops.npu` and `mlops.vela` in the demo's `.csolution.yml`. The Vela
node selects a system with `system`, a memory mode with `memory`, and optional
flags with `misc`. CMSIS resolves the INI from the device pack unless `ini`
specifies a custom file. Run CMSIS setup or build
to generate the `.cbuild-mlops.yml`, then pass it to the generator. For example:

```powershell
cbuild setup projects/object_detection/object_detection.csolution.yml --active DevKit-E8@Release --packs
uv run scripts/create_ai_layer.py projects/object_detection/object_detection.cbuild-mlops.yml
```

Pass `--project <name>` to generate a project's layer independently of the UI
selection. To generate every application layer from the repository root:

```powershell
Get-ChildItem projects/*/*.cproject.yml | ForEach-Object {
    uv run scripts/create_ai_layer.py --project $_.FullName
    if ($LASTEXITCODE -ne 0) { throw "AI layer generation failed: $($_.Name)" }
}
```

Declare the demo's inputs in `mlops.model.input`. Each quantized method has
`name` and `file` for its `.pt2`, with optional `safetensors` for split caches.
Use `forward` for a single-method model and mark CPU-only methods with `cpu`.
A `.pte` entry identifies a precompiled model or a companion PTE asset.

The generator reuses an existing PTE and restores any missing firmware bindings.
When the PTE is absent, it lowers the quantized inputs from the generated MLOps
file. To change the model, quantization or Vela settings, archive the selected
PTE first. Run the external quantizer separately, or use `--quantize` to refresh
the caches through the project's quantizer before lowering:

```powershell
uv run scripts/create_ai_layer.py --quantize
```

The generated `projects/<project>/ai_layer/` contains `model.pte`, its C interface,
the runtime and operator layer, and `generation.json`. Each cproject references
its own `ai_layer/ai_layer.clayer.yml`. Generate each project once, then regenerate
only after its model, quantization, Vela or storage settings change. Switching
projects does not require regeneration. Check the project in the script output
and in `projects/<project>/ai_layer/generation.json` before building.

After a successful export, the generator records the effective Vela settings in
the project's `model/network.yml`. Keep archived variants' network settings with
their original PTEs. The existing generation manifest binds the PTE and its
inputs to their hashes for build and flash verification.

### Generate the Stream graph and build

Run the selected project's `app.py`, for example:

```powershell
uv run projects/template_mram/app.py
```

Use `projects/template_ospi/app.py` or `projects/kws_micronet_l/app.py` for the
other applications. You can also run `uv run app.py` from the project folder.
Generated C++ and configuration files are checked in; regenerate them after
changing the graph. Graphviz `dot` also creates `generated/app.pdf` and a
thumbnail, `generated/app.png`, bounded by 320 x 240 pixels. Graphviz is optional;
if rendering is unavailable or fails, the generated code and DOT diagram remain
available.

To update only the graph pictures after a styling change, use:

```powershell
uv run projects/template_mram/app.py --graph-only
```

This updates only `generated/app.dot`, `app.png` and `app.pdf`. Projects with
multiple variants use `generated/graph_config.json` to redraw the variant
from the last firmware generation. Run the full generator to switch variants.

Each implemented project's `app.py` supplies `GRAPH_STYLE`: white rectangles with black borders
and labels by default, a fixed `PTE_COLOR` for all methods in its
`ai_layer/model.pte`, and shared saddle-brown borders and labels for explicitly
listed driver nodes. Keep each PTE's color stable and choose a distinct color
for a different PTE, including when adding a project. The generic `GraphStyle`
helper takes a mapping from node names to colors; it does not infer roles from
node classes or hardware requirements. CPU processing, including the speech
vocoders, uses the default style. The reserved Phonon entry point has no Stream
graph or graph artifacts yet.

Build the selected target with **CMSIS: Build Solution**. When using the CMSIS
Developer Assistant, use `cmsis_action` with `action: build`. Release uses
`-O3 -ffast-math`; Debug disables optimization.

## Flash and run

Follow the [Alif DevKit-E8 flashing guide](alif-e8-flashing.md) for board setup,
MRAM application loading and separate OSPI model programming.

Both spectrum templates keep firmware in MRAM. The MRAM template embeds its
model; the OSPI template reads its model directly from separately programmed
OSPI flash. Complete model programming before running an OSPI application, then
check the startup self-test and application output as described in its README.

## Add another project

Complete the [tool setup](#set-up-the-tools) first. The example below creates
`projects/my_network`; choose a different name if that directory already exists.

1. Copy the template that matches your model storage:

   ```powershell
   Copy-Item -LiteralPath projects/template_mram -Destination projects/my_network -Recurse
   Rename-Item -LiteralPath projects/my_network/template_mram.cproject.yml -NewName my_network.cproject.yml
   ```

   For a separately programmed OSPI model, use these commands instead:

   ```powershell
   Copy-Item -LiteralPath projects/template_ospi -Destination projects/my_network -Recurse
   Rename-Item -LiteralPath projects/my_network/template_ospi.cproject.yml -NewName my_network.cproject.yml
   ```

2. Replace `model/model.py` in the new project with your network. Adapt
   `model/quantize.py` to its model construction, representative inputs,
   preprocessing and quantization or import policy. Keep the `--solution` and
   `--project` arguments, project-ownership checks and shared cache-saving calls.
   Use the cache format and helpers in `scripts/quantized_model.py` to save the
   graph and tensors. That module provides cache I/O and compiler configuration;
   calibration policy belongs to the project.
3. Edit `projects/my_network/model/network.yml`. Set `network.name` and
   `network.variant` for the configured version. Review
   the project-relative `model`, `quantize`, `safetensors` and `graph` paths.
   Choose `mlops.vela` settings in the solution that match the model's memory placement. Keep
   model sources and caches inside the project. For MRAM, use `flash_ospi: false`;
   for OSPI, retain `flash_ospi: true` and a reserved `ospi` partition.
4. Adapt `app_main.cpp`, the nodes in `nodes/` and `nodes_impl/`, and the graph in
   `app.py` to your application. Change its imports to `projects.my_network.nodes`
   and update project-specific node `folder` properties. Update
   `model/model_test_data.h` with suitable test inputs, expected outputs and
   tolerances; quantization and AI layer generation do not write this header.
5. Update `linker_ac6.sct.src` and `my_network.cproject.yml` for the model's shapes,
   pool sizes, memory placement, components and source files. Rename copied
   template groups and connections as appropriate, keeping the Board and AI
   layer references. For OSPI, retain `ospi_startup.c`, the OSPI component and
   helper sources, the SRAM inference-pool section and the context filters.
6. Rename the copied solution to `my_network.csolution.yml` in the new project
   folder. Set the project entry to the cproject next to it:

   ```yaml
   - project: my_network.cproject.yml
   ```

   Update the target sets' `project-context` entries to use `my_network` and the
   appropriate build types. Keep `ProgramModel` for an OSPI project. Update the
   solution's `tmpdir` and MLOps description for the new project.
7. In VS Code, right-click `my_network.csolution.yml` and choose
   **CMSIS: Select as Active Solution**. In **CMSIS: Manage Solution Settings**,
   select the release target set, which contains `project-context: my_network.Release`.
8. Run CMSIS setup to generate the MLOps file, then replace the copied
   quantized caches and generate the new graph:

   ```powershell
   uv run scripts/create_ai_layer.py --project my_network --quantize
   uv run projects/my_network/app.py
   ```

   Confirm that the AI layer output and `projects/my_network/ai_layer/generation.json` identify
   `projects/my_network/my_network.cproject.yml`. The VS Code task
   **Model: Requantize and create AI layer** is an alternative to the first
   command and uses the saved CMSIS selection.
9. Run **CMSIS: Build Solution** and check that
   `my_network.Release+DevKit-E8` builds successfully. Follow the
   [flashing instructions](#flash-and-run) and verify your application's expected
   results. For OSPI, program the model separately before running inference.
10. Update the project's README metadata and
    [regenerate the catalog](#project-catalog). Replace any copied
    `model/benchmark.yml` with your application's own [benchmark records](#benchmark-records)
    and record the context `my_network.Release+DevKit-E8` for that build.

After changing the model or quantization policy, archive the PTE and use
`--quantize` to regenerate before rebuilding. For Vela changes, refresh CMSIS
MLOps and generate from the saved quantized caches. Other projects can be built
without regenerating them.

Reusable Python node descriptions live in `common/nodes/`; implementations live
in `common/nodes_impl/` under the appropriate backend. Keep application-specific
nodes in the project's `nodes/` and `nodes_impl/` folders, and board interfaces
in `board/<board>/`. See [shared implementations](../common/nodes_impl/README.md)
and [Stream runtime configuration](../common/stream/README.md) for details.

## Project catalog

Each `projects/<project>/README.md` must begin with YAML metadata:

```yaml
---
description: A one-line description of the demo.
category: audio
---
```

Categories are free-form labels such as `audio`, `image`, `video`, `speech`,
`music` or `text`. The generator converts them to lowercase and sorts categories
and project names alphabetically. Each table contains the project README link,
description, application graph thumbnail and `model/benchmark.yml` link. Clicking
the thumbnail opens `generated/app.pdf`. The graph column shows `missing` if
either the PDF or its PNG thumbnail is absent; the benchmark column shows
`missing` if no benchmark exists.

Set `catalog: false` in the README YAML header to retain an unfinished or
unsuccessful port without publishing it in the catalog. Omit that field or set
it to `true` only when the project is ready to appear there.

Edit `documentation/readme_header.md` to change the README introduction. After
editing that header, adding a project, changing its metadata or generating graph
images or a benchmark file, regenerate the root README:

```powershell
uv run scripts/update_catalog.py
```

The generator checks project metadata before writing the README. It places the
header first, followed by the generated catalog.

## Benchmark records

Store each project's latest results in `model/benchmark.yml` under
`benchmarks.networks`. Set `network.variant` to `fully_accurate`,
`fully_quantized`, or `lower_accuracy` for the version measured, using the value
from the corresponding model configuration. Give each entry
a `network.name` that is unique within its variant. For every
ExecuTorch method you benchmark, record `network.pte` as the project-relative
PTE path and `network.method` as the exported method name. Measure each method
independently with representative inputs, including when several methods
share a PTE. Keep one `benchmark` entry per configuration for each network,
with references to the matching UART capture and Vela summary when present.
Use a separate network entry for each variant of a method or workload.
Update each configuration's entry in place and use Git for its history.
Record any end-to-end measurements under their own workload name.

Keep hardware measurements in `measurements` and compiler estimates, such as
Vela bandwidth estimates, in `estimates`. Memory measurements cover model
storage, Ethos regions and ExecuTorch pool peaks. Each entry's `platform` identifies
the OS or RTOS and CPU, with an optional OS version. The
[benchmark schema guide](../schema/README.md#benchmark-yaml) includes a YAML
example and validation commands, and covers platforms such as Linux on Cortex-A.

## Validation checks

Run the checks relevant to your changes from the repository root:

| Check | Command |
| --- | --- |
| Network configuration files | `uv run scripts/validate_networks.py` |
| Network schema regression tests | `uv run tests/test_network_schema.py` |
| Benchmark files | `uv run scripts/validate_benchmarks.py` |
| Benchmark schema regression tests | `uv run tests/test_benchmark_schema.py` |
| Project script regression tests | `uv run tests/test_project_scripts.py` |
| DSP and renderer checks on Windows | `./tests/run_audio_tests.ps1 -PackRoot C:/ctools_pack` |
| Object detection processing, Stream ownership and camera rearm | `.venv/Scripts/python.exe tests/run_detection_tests.py --vcvars path/to/vcvars64.bat` |

The DSP and renderer checks require clang and installed CMSIS packs; adjust
`-PackRoot` to your installation. They also generate
`out/audio-spectrum-{linear,log}.ppm` previews. See the
[validation notes](audio-spectrum-validation.md) for board results and audio/LCD
processing contracts. Verify firmware changes on the board as well as on the host.

## Live object detection

`projects/object_detection` ports the original 192x192 INT8 face network through
PyTorch and ExecuTorch/Vela, preserving its quantization and two output heads.
Activate `projects/object_detection/object_detection.csolution.yml` and select
`DevKit-E8@Release`;
its cproject uses `projects/object_detection/ai_layer/`. Build/load/debug and UART capture
use the CMSIS Developer Assistant tools. Startup runs the four-fixture network
self-test, 100 measured forwards and optimized C preprocessing/decode checks.
The seven application nodes perform single-shot camera capture, crop, grayscale,
inline inference, model decoding, NMS and LCD publication within a 200 ms sampling
budget. A generated shallow RGB-view Duplicate makes eight scheduled firings and
72 bytes of FIFO storage. Common crop, grayscale and NMS nodes support other
geometries/strides and box capacities/thresholds; model formats, clipping,
capture/display ownership and frame pacing remain project-owned.

The LCD has an 800x480 logical landscape canvas, with a centered 384x384 preview.
One clockwise transform maps image and boxes to native 480x800 scanout. The E8
camera profile supplies 640x480 RGB565; existing projects keep their prior camera
settings and LCD/touch initializer. The detector uses display-only initialization
because camera and touch share I2C1 completion callback ownership.

See the project's [README](../projects/object_detection/README.md),
[live verification](../projects/object_detection/LIVE_VALIDATION.md),
[conversion report](../projects/object_detection/model/CONVERSION.md) and
[benchmark report](../projects/object_detection/model/BENCHMARK.md). Regenerate its
graph from either the repository root or project folder using `app.py`, then run
`scripts/update_catalog.py` after documentation or graph changes. Recheck the board
after firmware changes and leave it running. No labeled-dataset accuracy is implied
by the numerical fixtures or by live scene detections.
