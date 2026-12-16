# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Verify and package the 2× SPAN PTE beside the generated 3× OSPI model."""

import argparse
import json
from pathlib import Path
import sys

import yaml
from executorch.exir._serialize._program import _flatbuffer_to_program, _get_extended_header
from executorch.exir.schema import DataLocation

from inspect_pte import inspect_pte


PROJECT = Path(__file__).resolve().parents[1]
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import c_array, header
from create_model_flash import matches_config_hash
from quantized_model import cache_provenance, model_assets, primary_pte_path, sha256

METHODS = {"stem", "tail", *(f"sptb_{index}" for index in range(6))}
SCALE2_ASSET = Path("ai_layer/fully_accurate/span_x2.pte")
SCALE2_OFFSET = 5 * 1024 * 1024


def check_program(pte, scale, *, integer_io=False):
    extended = _get_extended_header(pte)
    if not extended or not 0 < extended.program_size <= extended.segment_base_offset < len(pte):
        raise ValueError(f"The {scale}× PTE must have separate delegate segments")
    flatbuffer = _flatbuffer_to_program(pte[:extended.program_size])
    if any(delegate.processed.location != DataLocation.SEGMENT
           for method in flatbuffer.execution_plan for delegate in method.delegates):
        raise ValueError(f"The {scale}× PTE contains inline delegate data")
    report = inspect_pte(pte)
    methods = report["methods"]
    if set(methods) != METHODS or "cmsis_operator_error" in report:
        raise ValueError(f"The {scale}× PTE does not use the complete SPAN runtime interface")
    if any(method["delegate_io_count_mismatches"] or method["delegate_io_value_mismatches"]
           for method in methods.values()):
        raise ValueError(f"The {scale}× PTE contains inconsistent delegate I/O")

    dtype = "CHAR" if integer_io else "FLOAT"

    def tensor(channels, edge):
        return {"shape": [1, channels, edge, edge], "dtype": dtype, "dim_order": [0, 1, 2, 3]}

    rgb_input = tensor(3, 21)
    rgb_output = tensor(3, 21 * scale)
    features = tensor(60, 21)
    for name, method in methods.items():
        inputs = [rgb_input] if name == "stem" else [features, features] if name == "tail" else [features]
        outputs = [rgb_output if name == "tail" else features]
        if method["inputs"] != inputs or method["outputs"] != outputs:
            raise ValueError(f"The {scale}× PTE method {name} does not match its {dtype} NCHW interface")
        if integer_io and method["cpu_ops"]:
            raise ValueError(f"The {scale}× INT8 PTE method {name} requires CPU operators: {method['cpu_ops']}")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scale2_pte", type=Path, help="Validated, segmented 2× SPAN PTE")
    parser.add_argument("--publish", action="store_true", help="Update the project and generated flash metadata")
    args = parser.parse_args()

    config_path = PROJECT / "model/network.yml"
    config = yaml.safe_load(config_path.read_text(encoding="utf-8"))
    network = config["network"]
    layer = PROJECT / "ai_layer"
    primary_path = primary_pte_path(PROJECT, network)
    report_path = primary_path.with_name("generation.json")
    generation = json.loads(report_path.read_text(encoding="utf-8"))
    primary = primary_path.read_bytes()
    scale2 = args.scale2_pte.read_bytes()

    if not network.get("flash_ospi") or not network.get("extract_delegate_segments"):
        raise ValueError("Generate the 3× OSPI layer with separate delegate segments first")
    if (not matches_config_hash(config_path, network["variant"], generation["config_sha256"]) or
            generation["pte_sha256"] != sha256(primary_path) or
            any(generation.get(key) != value for key, value in cache_provenance(PROJECT, network).items())):
        raise ValueError("The generated primary layer is out of sync with its network caches")
    main_operators = set(check_program(primary, 3)["cmsis_operator_components"])
    sr2_operators = set(check_program(scale2, 2)["cmsis_operator_components"])
    if not sr2_operators.issubset(main_operators):
        raise ValueError("The 2× PTE needs a different runtime component set")

    limit = network["ospi"]["size"]
    if len(primary) > SCALE2_OFFSET or len(scale2) > limit - SCALE2_OFFSET:
        raise ValueError("The two SPAN PTEs exceed their reserved flash ranges")
    address = network["ospi"]["address"] + SCALE2_OFFSET
    print(f"Verified 2× SPAN with {len(scale2)} bytes at {address:#010x}")
    if not args.publish:
        return

    source_path = layer / "model_pte.c"
    if source_path.read_text(encoding="utf-8") != c_array(primary, network):
        raise ValueError("Select the fully accurate root layer before publishing its 2× PTE")
    destination = PROJECT / SCALE2_ASSET
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(scale2)
    network.setdefault("assets", {})["sr2"] = {"file": SCALE2_ASSET.as_posix(), "address": address}
    assets = model_assets(PROJECT, network, len(primary))
    config_path.write_text(yaml.safe_dump(config, sort_keys=False), encoding="utf-8", newline="\n")
    source_path.write_text(c_array(primary, network), encoding="utf-8", newline="\n")
    (layer / "model_pte.h").write_text(header(network, primary, assets), encoding="utf-8", newline="\n")
    generation.update(assets=assets, config_sha256=sha256(config_path))
    report_path.write_text(json.dumps(generation, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
