#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate project-local ai_layer for the application selected in the CMSIS UI.

Run CMSIS setup or build first, then `uv run scripts/create_ai_layer.py [--quantize]`.
MLOps names the quantized graphs and optional weights. The script lowers them
with Vela when the selected PTE is missing. --quantize also refreshes the caches
through the project's quantizer before lowering a missing PTE.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zlib

from project_config import catalog_root, selected_project
from quantized_model import (cache_provenance, compile_spec, load_mlops, load_quantized_program,
                             method_configs, model_assets, primary_pte_path, sha256, vela_provenance)

PACK = "PyTorch::ExecuTorch"
SYMBOL = "model_pte"
OPERATOR_FAMILIES = {
    "aten": "Portable",
    "dim_order_ops": "Portable",
    "et_copy": "Portable",
    "quantized_decomposed": "Quantized",
    "cortex_m": "Cortex-M",
}
OPERATOR_ALIASES = {
    "_softmax": "softmax",
    "_adaptive_avg_pool2d": "adaptive_avg_pool2d",
    "_clone_dim_order": "clone_dim_order",
    "_to_dim_order_copy": "to_dim_order_copy",
    "_native_batch_norm_legit": "native_batch_norm",
    "_native_batch_norm_legit_no_training": "native_batch_norm",
    "copy_": "copy",
    "index_put_": "index_put",
    "_h2d_copy": "device_copy",
    "_d2h_copy": "device_copy",
    "choose_qparams_per_token_asymmetric": "choose_qparams",
    "quantize_per_token": "quantize",
    "dequantize_per_token": "dequantize",
    "embedding_2bit": "embedding2b",
    "embedding_4bit": "embedding4b",
    "quantized_depthwise_conv2d": "quantized_dw_conv2d",
    "quantized_transpose_conv2d": "quantized_tr_conv2d",
}


def pack_root(solution_dir):
    if value := os.environ.get("CMSIS_PACK_ROOT"):
        return Path(value)
    # The extension's exported build environment selects the installed packs.
    import yaml
    for directory in (solution_dir, *solution_dir.parents):
        environment = directory / ".cmsis/tools-environment.yml"
        if not environment.is_file():
            continue
        value = yaml.safe_load(environment.read_text())["cmsis-tools-environment"]["environment"]["variables"].get("CMSIS_PACK_ROOT")
        if value:
            return Path(value)
    if os.name == "nt":
        return Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData/Local")) / "Arm/Packs"
    return Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "arm/packs"


def executorch_pack(solution, solution_dir):
    pins = [p["pack"].partition("@")[2] for p in solution["packs"] if p["pack"].startswith(PACK + "@")]
    if len(pins) != 1 or not re.fullmatch(r"\d+\.\d+\.\d+", pins[0]):
        raise ValueError("Pin exactly one ExecuTorch pack version in the csolution")
    version = pins[0]
    path = pack_root(solution_dir) / "PyTorch/ExecuTorch" / version
    if not path.is_dir():
        raise ValueError(f"Install the solution's ExecuTorch pack through CMSIS first: {path}")
    from importlib.metadata import version as package_version
    if package_version("executorch") != version:
        raise ValueError("Python ExecuTorch version must match the csolution's runtime pack")
    return version, path


def prepare_quantized_model(solution_file, project_file, network, force=False):
    """Call the selected project's quantizer on first use or explicit request."""
    project_dir = project_file.parent
    caches = method_configs(network)
    if force or any(not (project_dir / settings[key]).is_file() for settings in caches.values()
                    for key in ("graph", "safetensors") if key in settings):
        script = project_dir / network["quantize"]
        if not script.is_file():
            raise ValueError(f"Project quantization script does not exist: {script}")
        print(f"[ai_layer] calling project quantizer: {script}", flush=True)
        subprocess.run([sys.executable, str(script), "--solution", str(solution_file),
                        "--project", str(project_file)],
                       cwd=project_dir, check=True)


def external_network(solution_file, solution, project_dir, network, *, require_files=True):
    """Use CMSIS-generated MLOps to select the method caches for conversion."""
    declared = solution["mlops"].get("model", {}).get("input")
    inputs = load_mlops(solution_file).get("model", {}).get("input")
    if declared != inputs:
        raise ValueError(f"Stale model inputs for {solution_file.name}. Run CMSIS setup or build.")
    if not isinstance(inputs, list) or not inputs:
        raise ValueError("mlops.model.input must be a non-empty list of quantized PT2 inputs")
    methods = {}
    names = set()
    assets = {name: (project_dir / asset["file"]).resolve() for name, asset in network.get("assets", {}).items()
              if Path(asset["file"]).suffix == ".pte"}
    for item in inputs:
        name = item["name"]
        if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*", name) or name in names:
            raise ValueError(f"Invalid or duplicate MLOps method name: {name!r}")
        names.add(name)
        if Path(item["file"]).suffix == ".pte":
            path = (solution_file.parent / item["file"]).resolve()
            if set(item) != {"name", "file"} or path != assets.pop(name, None) or not path.is_file():
                raise ValueError(f"{name}: expected the existing precompiled PTE declared as an asset: {path}")
            continue
        if set(item) - {"name", "file", "safetensors", "cpu"}:
            raise ValueError(f"{name}: expected file, optional safetensors and optional cpu")
        settings = {}
        for field, key, extension in (("file", "graph", ".pt2"), ("safetensors", "safetensors", ".safetensors")):
            if field == "safetensors" and field not in item:
                continue
            path = (solution_file.parent / item[field]).resolve()
            if path.suffix != extension or not path.is_relative_to(project_dir):
                raise ValueError(f"{name}: expected a {extension} input inside {project_dir}: {path}")
            if require_files and not path.is_file():
                raise ValueError(f"{name}: missing quantized input {path}. Run the project quantizer first.")
            settings[key] = path.relative_to(project_dir).as_posix()
        if "cpu" in item:
            settings["delegate"] = False
        methods[name] = settings
    if assets:
        raise ValueError(f"Missing precompiled inputs in mlops.model.input: {', '.join(assets)}")
    if not methods:
        raise ValueError("No quantized PT2 inputs declared in mlops.model.input")
    network = {key: value for key, value in network.items() if key not in {"graph", "safetensors", "methods"}}
    if methods.keys() == {"forward"} and methods["forward"].get("delegate", True):
        network.update(methods["forward"])
    else:
        network["methods"] = methods
    return network


def network_record(config_file, network, vela):
    """Update Vela and cache provenance while preserving unrelated YAML and comments."""
    import yaml

    original = config_file.read_bytes()
    text = original.decode("utf-8")
    newline = "\r\n" if "\r\n" in text else "\n"
    fields = ("graph", "safetensors", "methods", "vela")
    desired = {**network, "vela": vela}
    document = yaml.safe_load(text)
    previous = document["network"]
    node = next(value for key, value in yaml.compose(text).value if key.value == "network")
    if any(key.start_mark.column != 2 for key, _ in node.value) or node.flow_style:
        document["network"] = desired
        return yaml.safe_dump(document, sort_keys=False).replace("\n", newline).encode("utf-8")
    lines = text.splitlines(keepends=True)
    network_end = node.end_mark.line + bool(node.end_mark.column)
    existing = {key.value: (index, key) for index, (key, _) in enumerate(node.value)}
    edits = []
    for field in fields:
        if previous.get(field) == desired.get(field):
            continue
        block = ""
        if field in desired:
            block = "".join("  " + line + newline
                            for line in yaml.safe_dump({field: desired[field]}, sort_keys=False).splitlines())
        if field in existing:
            index, key = existing[field]
            start = key.start_mark.line
            end = node.value[index + 1][0].start_mark.line if index + 1 < len(node.value) else network_end
            while end > start + 1 and (not lines[end - 1].strip() or lines[end - 1].lstrip().startswith("#")):
                end -= 1
            edits.append((start, end, block))
        else:
            edits.append((network_end, network_end, block))
    for start, end, block in sorted(edits, reverse=True):
        if start == len(lines) and lines and not lines[-1].endswith(("\r", "\n")):
            lines[-1] += newline
        lines[start:end] = [block]
    return "".join(lines).encode("utf-8")


def export_model(program, spec, *, cpu_methods=(), inspection_callback=None,
                 extract_delegate_segments=False, alloc_graph_input=True,
                 quantized_inputs=()):
    """Lower one graph or named methods into one PTE.

    CPU-only methods, such as a token embedding lookup, must be named explicitly.
    Every other method must produce an Ethos delegate.
    An optional callback can record the lowered edge graphs before serialization.
    Extracted delegates remain in the same PTE file, but a DataLoader can stage
    their segments separately. Inline storage remains the existing default.
    When graph inputs are unplanned, the application supplies their storage.
    Selected forward inputs can use the delegate's quantized tensor format.
    """
    # Register CPU quantize/dequantize out variants used at float boundaries.
    import executorch.kernels.quantized  # noqa: F401
    from executorch.backends.arm.ethosu import EthosUPartitioner
    from executorch.exir import EdgeCompileConfig, ExecutorchBackendConfig, to_edge_transform_and_lower
    from executorch.exir.passes.memory_planning_pass import MemoryPlanningPass
    methods = program if isinstance(program, dict) else {"forward": program}
    cpu_methods = set(cpu_methods)
    unknown = cpu_methods - methods.keys()
    if unknown:
        raise ValueError(f"Unknown CPU-only methods: {sorted(unknown)}")
    partitioners = {name: [] if name in cpu_methods else [EthosUPartitioner(spec)]
                    for name in methods}
    edge = to_edge_transform_and_lower(methods, partitioner=partitioners,
                                      compile_config=EdgeCompileConfig(_check_ir_validity=False))
    if quantized_inputs:
        from executorch.exir.passes.quantize_io_pass import QuantizeInputs
        if methods.keys() != {"forward"} or cpu_methods:
            raise ValueError("Quantized input boundaries require a delegated forward method")
        edge = edge.transform([QuantizeInputs(edge, list(quantized_inputs), method_name="forward")])
    counts = {name: sum(node.op == "call_function" and "executorch_call_delegate" in str(node.target)
                       for node in edge.exported_program(name).graph.nodes)
              for name in edge.methods}
    missing = sorted(name for name, count in counts.items() if not count and name not in cpu_methods)
    if missing:
        raise ValueError(f"No Ethos-U delegate was generated for methods: {missing}")
    delegated = sum(counts.values())
    if not delegated:
        raise ValueError("No Ethos-U delegate was generated")
    if inspection_callback is not None:
        inspection_callback(edge)
    output = edge.to_executorch(ExecutorchBackendConfig(
        extract_delegate_segments=extract_delegate_segments,
        memory_planning_pass=MemoryPlanningPass(alloc_graph_input=alloc_graph_input)))
    return bytes(output.buffer), delegated


def pack_operator_components(pack):
    """Read the operator components and follow required conditions to CMSIS-NN."""
    root = ET.parse(next(pack.glob("*.pdsc"))).getroot()
    operators = {name: component.get("condition") for component in root.iter("component")
                 if component.get("Cgroup") == "ExecuTorch Operators"
                 and (name := component.get("Csub"))}
    requirements = {condition.get("id"): {entry.get("condition") for entry in condition.findall("require")}
                    for condition in root.iter("condition")}
    cmsis_nn = {"CMSIS-NN"}
    while dependent := {name for name, required in requirements.items() if required & cmsis_nn} - cmsis_nn:
        cmsis_nn.update(dependent)
    return set(operators), {name for name, condition in operators.items() if condition in cmsis_nn}


def operator_components(required, available):
    """Match serialized operator names to components listed in the pack manifest."""
    selected, unknown = set(), []
    for name in sorted(set(required)):
        ns, _, op = name.partition("::")
        if ns not in OPERATOR_FAMILIES:
            unknown.append(name)
            continue
        op = op.split(".", 1)[0]
        family = OPERATOR_FAMILIES[ns]
        alias = OPERATOR_ALIASES.get(op, op)
        candidates = [op, alias, alias.lstrip("_"),
                      re.sub(r"_(per_tensor|per_channel|byte|copy|nhwc)$", "", alias)]
        if match := next((f"{family} {candidate}" for candidate in candidates
                          if f"{family} {candidate}" in available), None):
            selected.add(match)
        else:
            unknown.append(name)
    if unknown:
        raise ValueError(f"Runtime pack has no operator components for {unknown}")
    return sorted(selected)


def components(pte, pack):
    from executorch.exir._serialize._program import deserialize_pte_binary

    available, _ = pack_operator_components(pack)
    program = deserialize_pte_binary(pte).program
    required = {operator.name for plan in program.execution_plan for operator in plan.operators}
    runtime = ["Runtime", "Kernel Utils", "Kernel Registration", "Backend EthosU"]
    return runtime, operator_components(required, available)


def c_array(pte, network):
    prefix = ('// Copyright 2026 Arm Limited and/or its affiliates.\n'
              '// SPDX-License-Identifier: Apache-2.0\n'
              '// Generated by scripts/create_ai_layer.py -- do not edit.\n')
    if "pte" in network:
        prefix += f'// Source PTE ({network["variant"]}): {network["pte"]}\n'
        for name, asset in network.get("assets", {}).items():
            prefix += f'// Source PTE ({name}): {asset["file"]}\n'
    prefix += '#include "model_pte.h"\n'
    if network["flash_ospi"]:
        if len(pte) > network["ospi"]["size"]:
            raise ValueError("PTE does not fit the project's OSPI partition")
        return prefix + f'const unsigned char *const {SYMBOL} = (const unsigned char *)0x{network["ospi"]["address"]:08x}UL;\nconst unsigned long {SYMBOL}_size = {len(pte)}UL;\n'
    rows = [", ".join(f"0x{b:02x}" for b in pte[i:i + 16]) for i in range(0, len(pte), 16)]
    return prefix + f'__attribute__((aligned(16), section(".rodata.model_pte"))) const unsigned char {SYMBOL}[] = {{\n  ' + ",\n  ".join(rows) + f'\n}};\nconst unsigned long {SYMBOL}_size = sizeof({SYMBOL});\n'


def header(network, pte, assets=None):
    declaration = f"*const {SYMBOL}" if network["flash_ospi"] else f"{SYMBOL}[]"
    asset_defines = "".join(
        f'#define MODEL_ASSET_{name.upper()}_ADDRESS 0x{asset["address"]:08x}UL\n'
        f'#define MODEL_ASSET_{name.upper()}_SIZE_BYTES {asset["size"]}U\n'
        f'#define MODEL_ASSET_{name.upper()}_CRC32 0x{asset["crc32"]:08x}U\n'
        for name, asset in (assets or {}).items())
    return f'''// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
// Generated by scripts/create_ai_layer.py -- do not edit.
#pragma once
#define MODEL_PTE_SIZE_BYTES {len(pte)}U
#define MODEL_PTE_CRC32 0x{zlib.crc32(pte):08x}U
{asset_defines}#ifdef __cplusplus
extern "C" {{
#endif
extern const unsigned char {declaration};
extern const unsigned long {SYMBOL}_size;
#ifdef __cplusplus
}}
#endif
'''


def clayer(network, runtime, operators, version, *, pack=None):
    import yaml
    # CMSIS-Toolbox turns group names into CMake targets; punctuation such as
    # commas produces an invalid target even though the YAML itself is valid.
    group_name = "Model " + re.sub(r"[^A-Za-z0-9_-]+", " ", network["name"]).strip()
    operator_components = []
    for name in operators:
        component = {"component": f"Machine Learning:ExecuTorch Operators:{name}"}
        if name == "Portable gelu":
            # This kernel explicitly handles IEEE infinities. Preserve those
            # semantics when the application enables AC6 -ffast-math globally.
            component["misc"] = [{"for-compiler": "AC6", "C-CPP": ["-fno-fast-math"]}]
        operator_components.append(component)
    layer = {"type": "AI", "description": network["name"], "packs": [{"pack": f"{PACK}@{version}"}],
             "define": [{"ET_LOG_ENABLED": 0}], "add-path": ["."],
             "components": ([{"component": f"Machine Learning:ExecuTorch:{c}"} for c in runtime]
                            + operator_components),
             "groups": [{"group": group_name, "files": [{"file": f"./{name}"} for name in
                        ("model_pte.c", "model_pte.h")]}]}
    if pack is not None and operators:
        _, cmsis_nn = pack_operator_components(pack)
        if cmsis_nn.intersection(operators):
            layer["packs"].append({"pack": "ARM::CMSIS-NN"})
            # CMSIS-NN's floating-point declarations need these in integer-only builds too.
            layer["define"].extend([{"ARM_NN_ENABLE_F32": 1}, {"ARM_NN_ENABLE_F16": 1}])
            layer["components"].append({"component": "CMSIS:NN Lib"})
    return "# Generated by scripts/create_ai_layer.py -- do not edit.\n" + yaml.safe_dump({"layer": layer}, sort_keys=False)


def layer_bindings(pte, project_dir, network, version, pack):
    """Build firmware bindings for the primary PTE and its archived PTE assets."""
    runtime, operators = components(pte, pack)
    assets = model_assets(project_dir, network, len(pte))
    for asset in assets.values():
        path = project_dir / asset["file"]
        if path.suffix == ".pte":
            _, asset_operators = components(path.read_bytes(), pack)
            operators = sorted(set(operators).union(asset_operators))
    files = {"model_pte.c": c_array(pte, network), "model_pte.h": header(network, pte, assets),
             "ai_layer.clayer.yml": clayer(network, runtime, operators, version, pack=pack)}
    return files, assets, operators


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mlops", nargs="?", type=Path, help="Generated .cbuild-mlops.yml for the demo solution")
    parser.add_argument("--solution", type=Path, help="Demo solution; defaults to the named project or active CMSIS solution")
    parser.add_argument("--project", help="Application name or cproject path; default: CMSIS UI selection")
    parser.add_argument("--quantize", action="store_true", help="Refresh project quantization caches before lowering a missing PTE")
    args = parser.parse_args()
    if args.mlops:
        if not args.mlops.name.endswith(".cbuild-mlops.yml"):
            parser.error("positional path must end with .cbuild-mlops.yml")
        if args.solution:
            parser.error("specify either the generated MLOps file or --solution")
        args.solution = args.mlops.with_name(args.mlops.name.replace(".cbuild-mlops.yml", ".csolution.yml"))
    solution_file, solution, project_file, config_file, network = selected_project(args.solution, args.project)
    print(f"[ai_layer] selected project: {project_file}", flush=True)
    project_dir = project_file.parent
    layer_dir = project_dir / "ai_layer"
    model_path = primary_pte_path(project_dir, network)
    if model_path.is_file():
        if args.quantize:
            parser.error(f"Archive the existing PTE before refreshing its quantization caches: {model_path}")
        missing = [name for name in ("model_pte.c", "model_pte.h", "ai_layer.clayer.yml")
                   if not (layer_dir / name).is_file()]
        if missing:
            version, pack = executorch_pack(solution, solution_file.parent)
            bindings, _, _ = layer_bindings(model_path.read_bytes(), project_dir, network, version, pack)
            for name in missing:
                (layer_dir / name).write_text(bindings[name], encoding="utf-8", newline="\n")
        print(f"[ai_layer] reused existing PTE: {model_path}", flush=True)
        return
    version, pack = executorch_pack(solution, solution_file.parent)
    spec = compile_spec(solution_file)
    vela = vela_provenance(spec, project_dir)
    if args.quantize:
        external = external_network(solution_file, solution, project_dir, network, require_files=False)
        if method_configs(external) != method_configs(network):
            parser.error("MLOps selects different caches from the project quantizer. Run the external quantizer separately.")
        prepare_quantized_model(solution_file, project_file, network, force=True)
        _, _, _, _, network = selected_project(solution_file, args.project)
    network = external_network(solution_file, solution, project_dir, network)
    backend_options = {"extract_delegate_segments": network.get("extract_delegate_segments", False),
                       "alloc_graph_input": network.get("alloc_graph_input", True),
                       "quantized_inputs": network.get("quantized_inputs", ())}
    if "methods" in network:
        settings = method_configs(network)
        programs = {name: load_quantized_program(spec.target, project_dir, method)
                    for name, method in settings.items()}
        cpu_methods = [name for name, method in settings.items() if not method.get("delegate", True)]
        pte, delegated = export_model(programs, spec, cpu_methods=cpu_methods, **backend_options)
    else:
        program = load_quantized_program(spec.target, project_dir, network)
        pte, delegated = export_model(program, spec, **backend_options)
    bindings, assets, operators = layer_bindings(pte, project_dir, network, version, pack)
    config_bytes = network_record(config_file, network, vela)
    model_path.parent.mkdir(parents=True, exist_ok=True)
    with model_path.open("xb") as stream:
        stream.write(pte)
    for name, content in bindings.items():
        (layer_dir / name).write_text(content, encoding="utf-8", newline="\n")
    if config_bytes != config_file.read_bytes():
        config_file.write_bytes(config_bytes)
    report = {"project": project_file.relative_to(catalog_root(solution_file)).as_posix(),
              "config_sha256": sha256(config_file), "pte_sha256": hashlib.sha256(pte).hexdigest(),
              **cache_provenance(project_dir, network),
              "assets": assets,
              "flash_ospi": network["flash_ospi"],
              "extract_delegate_segments": network.get("extract_delegate_segments", False),
              "delegates": delegated, "operators": operators, "pte_bytes": len(pte)}
    if not backend_options["alloc_graph_input"]:
        report["alloc_graph_input"] = False
    if backend_options["quantized_inputs"]:
        report["quantized_inputs"] = backend_options["quantized_inputs"]
    model_path.with_name("generation.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"[ai_layer] wrote {layer_dir}: {len(pte)} bytes, {delegated} Ethos-U delegate(s), {operators}")


if __name__ == "__main__":
    # FlatBuffer serialization invokes a compiler and cleans scratch files. Keep
    # CLI scratch files inside this repository in restricted environments.
    scratch = Path(__file__).resolve().parents[1] / "tmp"
    scratch.mkdir(exist_ok=True)
    tempfile.tempdir = str(scratch)
    main()
