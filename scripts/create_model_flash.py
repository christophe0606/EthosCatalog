#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare a model-only cbuild-run file for the selected project; never flash.

MRAM projects need only the ordinary application load and produce no separate
model programming file. OSPI projects use their model/network.yml partition and the
project-local PTE. Program the resulting file with CMSIS flash.
"""
import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re

import yaml

from project_config import catalog_root, selected_project
from create_ai_layer import c_array, header, sha256
from quantized_model import cache_provenance, model_assets, primary_pte_path


class IndentedDumper(yaml.SafeDumper):
    def increase_indent(self, flow=False, indentless=False):
        return super().increase_indent(flow, False)


def matches_config_hash(config_file, variant, expected_hash):
    content = config_file.read_bytes()
    if hashlib.sha256(content).hexdigest() == expected_hash:
        return True
    if variant != "fully_accurate":
        return False
    # Accept a pre-variant layer when only the baseline label was added.
    legacy, count = re.subn(rb"(?m)^  variant: fully_accurate\r?\n", b"", content)
    return count == 1 and hashlib.sha256(legacy).hexdigest() == expected_hash


def prepare_model_flash(solution_file, project_file, config_file, network, model,
                        application_run, output, algorithm=None):
    """Write and verify the model-only programming manifest for a generated layer."""
    generation_file = model.with_name("generation.json")
    report = json.loads(generation_file.read_text(encoding="utf-8"))
    assets = model_assets(project_file.parent, network, model.stat().st_size)
    if (report["project"] != project_file.relative_to(catalog_root(solution_file)).as_posix()
            or not matches_config_hash(config_file, network["variant"], report["config_sha256"])
            or report["pte_sha256"] != sha256(model)
            or any(report.get(key) != value for key, value in cache_provenance(project_file.parent, network).items())
            or report.get("assets", {}) != assets
            or not report["flash_ospi"]):
        raise ValueError("Generated layer does not match the selected project/config/cache/model; regenerate it before preparing a flash file")
    if "pte" in network:
        layer = project_file.parent / "ai_layer"
        pte = model.read_bytes()
        if ((layer / "model_pte.c").read_text(encoding="utf-8") != c_array(pte, network) or
                not (layer / "model_pte.h").read_text(encoding="utf-8").startswith(header(network, pte, assets))):
            raise ValueError("The root AI layer selects a different PTE. Select the matching variant before preparing its flash file")
    run = deepcopy(yaml.safe_load(application_run.read_text(encoding="utf-8"))["cbuild-run"])
    address, partition_size = network["ospi"]["address"], network["ospi"]["size"]
    size = model.stat().st_size
    if size > partition_size:
        raise ValueError("Model exceeds its project's OSPI partition")
    algorithms = [item for item in run.get("programming", [])
                  if item["start"] <= address and address + partition_size <= item["start"] + item["size"]]
    if algorithm and len(algorithms) > 1:
        # A project loader can overlap the pack's default flash range. Preserve
        # the RAM/range settings of the explicitly selected existing entry.
        algorithms = [item for item in algorithms
                      if (application_run.resolve().parent / item["algorithm"]).resolve() == algorithm.resolve()]
    if len(algorithms) != 1:
        raise ValueError("Expected one programming algorithm covering the entire project model partition")
    if algorithm:
        algorithm = algorithm.resolve()
        if not algorithm.is_file():
            raise ValueError("Requested flash algorithm does not exist")
        algorithms[0]["algorithm"] = algorithm.as_posix()
    else:
        # cbuild-run paths are relative to the original file, not this new file.
        algorithms[0]["algorithm"] = (application_run.resolve().parent / algorithms[0]["algorithm"]).resolve().as_posix()
    run["generated-by"] = "scripts/create_model_flash.py (model-only)"
    run["solution"] = solution_file.as_posix()
    pname = network.get("ospi", {}).get("pname", "M55_HP")
    debugger = run.setdefault("debugger", {})
    debugger.update({"start-pname": pname, "connect": "attach",
                     "load-setup": {"halt": True, "pre-reset": "off", "post-reset": "off"}})
    run["output"] = [{"file": model.as_posix(), "type": "bin", "load": "image",
                      "load-offset": address, "pname": pname,
                      "info": f"{network['name']} PTE, SHA256 {report['pte_sha256']}"}]
    run["output"].extend({"file": (project_file.parent / asset["file"]).resolve().as_posix(),
                          "type": "bin", "load": "image", "load-offset": asset["address"], "pname": pname,
                          "info": f"{network['name']} {name}, SHA256 {asset['sha256']}"}
                         for name, asset in assets.items())
    run["programming"] = algorithms
    memories = run.setdefault("system-resources", {}).setdefault("memory", [])
    if not any(item["start"] <= address and address + partition_size <= item["start"] + item["size"] for item in memories):
        memories.append({"name": "OSPI_MODEL", "access": "rx", "start": address,
                         "size": partition_size, "default": False})
    if not any(item["start"] == 0 for item in memories):
        memories.append({"name": "ITCM", "access": "rwx", "start": 0, "size": 0x40000, "default": False})
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(yaml.dump({"cbuild-run": run}, Dumper=IndentedDumper, sort_keys=False), encoding="utf-8")
    print(f"Prepared {output}: {network['name']}, {size} bytes at {address:#x}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--solution", type=Path, help="Demo solution; defaults to the named project or active CMSIS solution")
    parser.add_argument("--project", help="Application name or cproject path; default: CMSIS UI selection")
    parser.add_argument("--run", type=Path, help="Application cbuild-run from the selected target (required for OSPI)")
    parser.add_argument("--output", type=Path, help="Default: out/<project>-model.cbuild-run.yml")
    parser.add_argument("--algorithm", type=Path, help="Optional locally built OSPI FLM")
    args = parser.parse_args()
    solution_file, _, project_file, config_file, network = selected_project(args.solution, args.project)
    output = args.output or catalog_root(solution_file) / f"out/{project_file.stem.removesuffix('.cproject')}-model.cbuild-run.yml"
    if not network["flash_ospi"]:
        print(f"{network['name']}: flash_ospi is false; the model is embedded in the application. Load the application into MRAM with CMSIS.")
        return
    if not args.run:
        parser.error("OSPI projects require --run <application>.cbuild-run.yml")
    model = primary_pte_path(project_file.parent, network)
    prepare_model_flash(solution_file, project_file, config_file, network, model,
                        args.run, output, args.algorithm)


if __name__ == "__main__":
    main()
