# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Publish a SPAN comparison PTE, pre-Vela caches and conversion report."""

import argparse
from hashlib import sha256
from importlib.metadata import version
import json
from pathlib import Path
import shutil
from statistics import median
import sys
import zlib

import yaml

PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT.parents[1] / "scripts"))
from quantized_model import cache_provenance
from validate_networks import load_network, validation_errors, validator


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pte", type=Path, help="PTE and companion files produced by staged_quantize.py")
    args = parser.parse_args()
    report = json.loads(args.pte.with_suffix(".json").read_text(encoding="utf-8"))
    pte = args.pte.read_bytes()
    scale, variant = report["scale"], report["variant"]
    if scale not in (2, 3) or variant not in ("fully_accurate", "lower_accuracy", "fully_quantized"):
        raise ValueError("Unsupported SPAN scale or variant")

    plan = report["pte"]
    pte_hash = sha256(pte).hexdigest()
    expected = {"stem", *(f"sptb_{index}" for index in range(6)), "tail"}
    if (report.get("error") or len(pte) != plan["pte_bytes"] or set(plan["methods"]) != expected
            or set(report["method_nodes"]) != expected):
        raise ValueError("Expected a complete eight-method SPAN export")
    if plan.get("sha256") != pte_hash:
        raise ValueError("The conversion report describes a different PTE")
    if "cmsis_operator_error" in plan:
        raise ValueError(plan["cmsis_operator_error"])
    if not report["extract_delegate_segments"] or pte[8:12] != b"eh00":
        raise ValueError("Expected segmented PTE data")
    for name, method in plan["methods"].items():
        if method["delegate_io_count_mismatches"] or method["delegate_io_value_mismatches"]:
            raise ValueError(f"{name} has inconsistent delegate I/O")
    integer_interfaces = report.get("integer_interfaces")
    if integer_interfaces is not None and (
            variant != "fully_quantized" or set(integer_interfaces) != expected
            or any(method["cpu_ops"] or not method["ethos_u_delegates"]
                   or any(tensor["dtype"] != "CHAR" for tensor in method["inputs"] + method["outputs"])
                   for method in plan["methods"].values())):
        raise ValueError("Full INT8 publication requires all eight methods to have INT8 I/O and run on Ethos")

    relative = Path(f"model/exports/{variant}/x{scale}")
    directory = PROJECT / relative
    # The default CMSIS solution already names the fully accurate x3 caches here.
    cache_relative = relative.parent.parent if (variant, scale) == ("fully_accurate", 3) else relative
    model_path = Path(f"ai_layer/{variant}/span_x{scale}.pte")
    copies = [(args.pte, PROJECT / model_path)]
    methods = {}
    source_caches = {}
    for name in report["method_nodes"]:
        methods[name] = {}
        source_caches[name] = {}
        for key, extension in (("graph", "pt2"), ("safetensors", "safetensors")):
            filename = f"{args.pte.stem}_{name}.{extension}"
            source = args.pte.with_name(filename)
            if not source.is_file():
                raise FileNotFoundError(source)
            cache_path = cache_relative / filename
            copies.append((source, PROJECT / cache_path))
            methods[name][key] = cache_path.as_posix()
            source_caches[name][key] = source.resolve()
    if plan.get("method_caches") != cache_provenance(PROJECT, {"methods": source_caches})["method_caches"]:
        raise ValueError("The method caches do not match the conversion report")

    accuracy = list(report["holdout"].values())
    psnrs = [row["quantized_vs_float_rgb_psnr_db"] for row in accuracy
             if row["quantized_vs_float_rgb_psnr_db"] is not None]
    summary = {
        "max_absolute_float_error": max(row["max_absolute_float_error"] for row in accuracy),
        "minimum_vs_float_rgb_psnr_db": min(psnrs, default=None),
        "median_vs_float_rgb_psnr_db": median(psnrs) if psnrs else None,
        "scope": f"{len(accuracy)} held-out 21-pixel tiles before Vela, compared with the pretrained FP32 tile model",
    }
    network = load_network(PROJECT / "model/network.yml")
    network.pop("assets", None)
    variant_label = "" if variant == "fully_accurate" else f" {variant}"
    network.update(name=f"SPAN x{scale} tile21 staged{variant_label}", variant=variant,
                   pte=model_path.as_posix(), methods=methods)
    network["quantization"]["error"] = summary
    network["quantization"]["quantization"] = "full" if integer_interfaces is not None else "partial"
    config = {"network": network}
    errors = list(validation_errors(config, validator()))
    if errors:
        raise ValueError("\n".join(errors))

    directory.mkdir(parents=True, exist_ok=True)
    (PROJECT / model_path.parent).mkdir(parents=True, exist_ok=True)
    for source, destination in copies:
        if source.resolve() != destination.resolve():
            shutil.copyfile(source, destination)
    if (sha256((PROJECT / model_path).read_bytes()).hexdigest() != pte_hash or
            cache_provenance(PROJECT, network)["method_caches"] != plan["method_caches"]):
        raise ValueError("The published files changed during copying")
    report["accuracy_summary"] = summary
    report["tool_versions"] = {package: version(package)
                               for package in ("torch", "torchao", "executorch", "ethos-u-vela")}
    plan.update(path=model_path.as_posix(), crc32=zlib.crc32(pte))
    plan.setdefault("program_bytes", int.from_bytes(pte[16:24], "little"))
    for method in plan["methods"].values():
        method.pop("vela_streams", None)
    (directory / "network.yml").write_text(yaml.safe_dump(config, sort_keys=False), encoding="utf-8", newline="\n")
    report_path = directory / "conversion.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"Published SPAN {variant} x{scale} in {relative.as_posix()}")


if __name__ == "__main__":
    main()
