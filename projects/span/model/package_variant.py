#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare the SPAN AI layer and optional OSPI manifest for a converted variant."""

import argparse
from hashlib import sha256
import json
import math
from pathlib import Path

import yaml

from add_scale2 import PROJECT, ROOT, SCALE2_OFFSET, check_program
from create_ai_layer import c_array, clayer, components, executorch_pack, header
from create_model_flash import matches_config_hash, prepare_model_flash
from project_config import model_inputs_record
from quantized_model import cache_provenance, model_assets, primary_pte_path
from validate_networks import load_network


METHODS = ("stem", *(f"sptb_{index}" for index in range(6)), "tail")
PROGRAM_CAPACITY = 704 * 1024
# Both models share the same total NPU-visible SRAM reservation. The global
# A8W8 plan trades part of the activation arena for more delegate scratch.
POOL_CAPACITIES = {"fully_accurate": (1056 * 1024, 672 * 1024),
                   "lower_accuracy": (1056 * 1024, 672 * 1024),
                   "fully_quantized": (912 * 1024, 816 * 1024)}


def check_integer_interfaces(interfaces, scale):
    """Verify the INT8 interfaces can exchange codes without CPU rescaling."""
    if set(interfaces) != set(METHODS):
        raise ValueError(f"Missing {scale}× integer method encodings")
    incoming = {"scale": 1 / 255, "zero_point": -128}
    for name in METHODS:
        entry = interfaces[name]
        expected = [incoming, interfaces["stem"]["output"]] if name == "tail" else [incoming]
        if entry["inputs"] != expected:
            raise ValueError(f"The {scale}× {name} input encoding differs from its producer")
        incoming = entry["output"]
        if not math.isfinite(incoming["scale"]) or incoming["scale"] <= 0 or not -128 <= incoming["zero_point"] <= 127:
            raise ValueError(f"The {scale}× {name} has an invalid INT8 output encoding")


def read_export(variant, scale):
    directory = PROJECT / "model/exports" / variant / f"x{scale}"
    network = load_network(directory / "network.yml")
    report = json.loads((directory / "conversion.json").read_text(encoding="utf-8"))
    plan = report["pte"]
    path = (PROJECT / plan["path"]).resolve()
    if (path != primary_pte_path(PROJECT, network)
            or path != PROJECT / f"ai_layer/{variant}/span_x{scale}.pte" or network["variant"] != variant
            or report["variant"] != variant or report["scale"] != scale):
        raise ValueError(f"Expected a matching {scale}× {variant} export in {directory}")
    binary = path.read_bytes()
    if plan["sha256"] != sha256(binary).hexdigest() or any(
            plan.get(key) != value for key, value in cache_provenance(PROJECT, network).items()):
        raise ValueError(f"{path} does not match its conversion report")
    integer_io = network["quantization"]["quantization"] == "full"
    if integer_io:
        if variant != "fully_quantized":
            raise ValueError("Full INT8 interfaces are supported for the fully_quantized variant")
        check_integer_interfaces(report["integer_interfaces"], scale)
    inspection = check_program(binary, scale, integer_io=integer_io)
    if inspection["program_bytes"] > PROGRAM_CAPACITY:
        raise ValueError(f"{scale}× {variant} Program exceeds the board's SRAM shadow")
    methods = inspection["methods"]
    arena_capacity, temp_capacity = POOL_CAPACITIES[variant]
    if any(len(method["activation_arenas_bytes"]) != 1 or
           method["activation_arenas_bytes"][0] > arena_capacity or
           method["max_delegate_scratch_bytes"] > temp_capacity for method in methods.values()):
        raise ValueError(f"{scale}× {variant} exceeds the board's planned arena or scratch space")
    counts = [methods[name]["ethos_u_delegates"] for name in METHODS]
    benchmark = report["benchmark_reference"]
    samples = benchmark["methods"]["tail"]["samples"]
    if any(count <= 0 for count in counts) or len(samples) != 3 or not all(map(math.isfinite, samples)):
        raise ValueError(f"{scale}× {variant} is missing its fixture or delegation expectations")
    tail_step = benchmark.get("tail_quantization_step")
    invalid_step = tail_step is not None and (not math.isfinite(tail_step) or tail_step <= 0)
    if invalid_step or (variant == "lower_accuracy" and tail_step is None):
        raise ValueError(f"{scale}× {variant} needs the calibrated RGB output quantization step")
    # Vela's INT8 rounding can differ by one final RGB code from PT2.
    tolerance = tail_step + 1e-6 if tail_step else 0.001
    return network, path, binary, counts, samples, tolerance


def expectations_header(variant, exports):
    arena_capacity, temp_capacity = POOL_CAPACITIES[variant]
    lines = [f"#define SPAN_MODEL_ARENA_BYTES {arena_capacity}",
             f"#define SPAN_MODEL_TEMP_BYTES {temp_capacity}"]
    if variant == "fully_quantized":
        lines.append("#define SPAN_MODEL_BENCHMARK_ONLY 1")
        integer_io = {result[0]["quantization"]["quantization"] == "full" for result in exports.values()}
        if len(integer_io) != 1:
            raise ValueError("Both SPAN scales must use the same interface type")
        if True in integer_io:
            lines.append("#define SPAN_MODEL_INTEGER_IO 1")
    for scale, (_, _, _, counts, samples, tolerance) in exports.items():
        calls = ", ".join(map(str, counts))
        values = ", ".join(f"{value:.9e}F" for value in samples)
        lines.append(f"#define SPAN_MODEL_X{scale}_EXPECTATIONS {{{{{calls}}}, {{{values}}}, {tolerance:.9e}F}}")
    return "\n" + "\n".join(lines) + "\n"


def baseline():
    config_path = PROJECT / "model/network.yml"
    network = load_network(config_path)
    model = primary_pte_path(PROJECT, network)
    primary = model.read_bytes()
    assets = model_assets(PROJECT, network, len(primary))
    report = json.loads(model.with_name("generation.json").read_text(encoding="utf-8"))
    if (not matches_config_hash(config_path, network["variant"], report["config_sha256"])
            or report["pte_sha256"] != sha256(primary).hexdigest()
            or report["assets"] != assets
            or any(report.get(key) != value for key, value in cache_provenance(PROJECT, network).items())):
        raise ValueError("The fully accurate PTEs do not match their generation report")
    sr2 = (PROJECT / assets["sr2"]["file"]).read_bytes()
    return config_path, network, model, primary, sr2, assets


def comparison(variant):
    exports = {scale: read_export(variant, scale) for scale in (2, 3)}
    network, model, primary, *_ = exports[3]
    sr2_network, sr2_path, sr2, *_ = exports[2]
    if not all(config.get("flash_ospi") and config.get("extract_delegate_segments")
               for config in (network, sr2_network)) or network["ospi"] != sr2_network["ospi"]:
        raise ValueError("Both scales must use the same segmented OSPI deployment settings")
    # Round up to an erase sector so the two images can be programmed independently.
    sector_size = 64 * 1024
    offset = max(SCALE2_OFFSET, (len(primary) + sector_size - 1) // sector_size * sector_size)
    network["assets"] = {"sr2": {"file": sr2_path.relative_to(PROJECT).as_posix(),
                                 "address": network["ospi"]["address"] + offset}}
    config_path = PROJECT / ("model/network.yml" if variant == "fully_accurate"
                             else f"model/exports/{variant}/x3/network.yml")
    return config_path, network, model, primary, sr2, model_assets(PROJECT, network, len(primary)), exports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=("fully_accurate", "lower_accuracy", "fully_quantized"))
    parser.add_argument("--run", type=Path, help="Application cbuild-run with the OSPI programming algorithm")
    parser.add_argument("--output", type=Path, help="Model-only cbuild-run output")
    parser.add_argument("--algorithm", type=Path, help="OSPI algorithm when the run file lists multiple matches")
    args = parser.parse_args()
    if (args.output or args.algorithm) and not args.run:
        parser.error("--output and --algorithm require --run")

    legacy_baseline = args.variant == "fully_accurate" and not all(
        (PROJECT / f"model/exports/fully_accurate/x{scale}/conversion.json").is_file() for scale in (2, 3)
    )
    if legacy_baseline:
        config_path, network, model, primary, sr2, assets = baseline()
        extra_header = ""
    else:
        config_path, network, model, primary, sr2, assets, exports = comparison(args.variant)
        extra_header = expectations_header(args.variant, exports)
    solution_file = ROOT / "projects/span/span.csolution.yml"
    project_file = PROJECT / "span.cproject.yml"
    solution = yaml.safe_load(solution_file.read_text(encoding="utf-8"))["solution"]
    solution_data = model_inputs_record(solution_file, PROJECT, network, config_path)
    version, pack = executorch_pack(solution, ROOT)
    runtime, primary_operators = components(primary, pack)
    _, sr2_operators = components(sr2, pack)
    operators = sorted(set(primary_operators) | set(sr2_operators))

    layer = PROJECT / "ai_layer"
    generated = {"model_pte.c": c_array(primary, network),
                 "model_pte.h": header(network, primary, assets) + extra_header,
                 "ai_layer.clayer.yml": clayer(network, runtime, operators, version, pack=pack)}
    if not legacy_baseline:
        config_path.write_text(yaml.safe_dump({"network": network}, sort_keys=False), encoding="utf-8", newline="\n")
        report = {"project": project_file.relative_to(ROOT).as_posix(),
                  "config_sha256": sha256(config_path.read_bytes()).hexdigest(),
                  "pte_sha256": sha256(primary).hexdigest(), **cache_provenance(PROJECT, network),
                  "assets": assets, "flash_ospi": True, "operators": operators}
        model.with_name("generation.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    for name, content in generated.items():
        (layer / name).write_text(content, encoding="utf-8", newline="\n")
    solution_file.write_bytes(solution_data)
    print(f"Selected {args.variant} in {layer.relative_to(ROOT)}")
    if args.run:
        output = args.output or ROOT / "out" / f"span-{args.variant}-model.cbuild-run.yml"
        prepare_model_flash(solution_file, project_file, config_path, network, model, args.run, output, args.algorithm)


if __name__ == "__main__":
    main()
