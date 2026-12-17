# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Select a verified local PTE for OSPI programming or generate the MRAM binding."""

import argparse
import hashlib
import json
from pathlib import Path
import sys
from zlib import crc32

import yaml

PROJECT = Path(__file__).resolve().parents[1]
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import executorch_pack, layer_bindings
from create_model_flash import prepare_model_flash
from quantized_model import cache_provenance, model_assets


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=("fully_quantized", "fully_accurate", "lower_accuracy"))
    parser.add_argument("--run", type=Path, default=ROOT / "out/ocria_nano+DevKit-E8.cbuild-run.yml")
    parser.add_argument("--mram", action="store_true", help="Generate a separate embedded A8W4 binding")
    args = parser.parse_args()
    variant = args.variant
    layer = PROJECT / "ai_layer"
    model = layer / variant / "model.pte"
    generation = model.with_name("generation.json")
    report = json.loads(generation.read_text(encoding="utf-8"))
    data = model.read_bytes()
    if report["variant"] != variant or hashlib.sha256(data).hexdigest() != report["pte_sha256"]:
        raise ValueError("PTE differs from conversion evidence")
    config = PROJECT / "model/network.yml"
    network = yaml.safe_load(config.read_text(encoding="utf-8"))["network"]
    solution = PROJECT / "ocria_nano.csolution.yml"
    project = PROJECT / "ocria_nano.cproject.yml"
    version, pack = executorch_pack(yaml.safe_load(solution.read_text(encoding="utf-8"))["solution"], PROJECT)
    if args.mram:
        if variant != "lower_accuracy" or crc32(data) != 0xCC7DC7A3:
            raise ValueError("MRAM context requires the measured A8W4 PTE with CRC cc7dc7a3")
        network.update(variant=variant, pte=model.relative_to(PROJECT).as_posix(), flash_ospi=False)
        bindings, _, _ = layer_bindings(data, PROJECT, network, version, pack)
        destination = layer / "mram"
        destination.mkdir(exist_ok=True)
        for name, content in bindings.items():
            path = destination / name
            if not path.exists() or path.read_bytes() != content.encode("utf-8"):
                path.write_text(content, encoding="utf-8", newline="\n")
        return
    active = network["variant"] == variant
    network.update(variant=variant, pte=model.relative_to(PROJECT).as_posix())
    for method in ("detect", "recognize"):
        network["methods"][method] = {
            "graph": f"model/cache/{variant}/{method}.pt2",
            "safetensors": f"model/cache/{variant}/{method}.safetensors",
        }
    cache = cache_provenance(PROJECT, network)
    if any(report.get(key) != value for key, value in cache.items()):
        raise ValueError("Model caches differ from conversion evidence")
    directory = PROJECT / "out/benchmark"
    directory.mkdir(parents=True, exist_ok=True)
    if not active:
        config = directory / f"{variant}.network.yml"
        config.write_text(yaml.safe_dump({"network": network}), encoding="utf-8")
    report.update(project=project.relative_to(ROOT).as_posix(),
                  config_sha256=hashlib.sha256(config.read_bytes()).hexdigest(),
                  flash_ospi=True, assets=model_assets(PROJECT, network, len(data)))
    bindings, _, _ = layer_bindings(data, PROJECT, network, version, pack)
    for name, content in bindings.items():
        (layer / name).write_text(content, encoding="utf-8", newline="\n")
    generation.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    prepare_model_flash(solution, project, config, network, model, args.run,
                        directory / f"{variant}.cbuild-run.yml",
                        ROOT / "board/flash/DevKit-E8_IS25WX.FLM")


if __name__ == "__main__":
    main()
