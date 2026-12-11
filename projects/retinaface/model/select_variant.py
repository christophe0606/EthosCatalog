# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Select a compiled RetinaFace variant and regenerate its project AI bindings."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys

import yaml

PROJECT = Path(__file__).resolve().parents[1]
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import c_array, clayer, components, executorch_pack, header
from project_config import model_inputs_record
from quantized_model import cache_provenance
from validate_networks import load_network, validation_errors, validator

CONFIG = PROJECT / "model/network.yml"
LAYER = PROJECT / "ai_layer"
PUBLISHED = {
    "fully_quantized": ("fully_quantized_pte.json", "model/generated"),
    "lower_accuracy": ("lower_accuracy.json", "model/generated/lower_accuracy"),
    "lower_accuracy_int8": ("lower_accuracy_int8.json", "model/generated/lower_accuracy"),
}


def select(variant):
    evidence, cache = PUBLISHED[variant]
    report = json.loads((PROJECT / "model/evidence" / evidence).read_text(encoding="utf-8"))
    network = load_network(CONFIG)
    relative_pte = f"ai_layer/{variant}/model.pte"
    pte_path = PROJECT / relative_pte
    if variant == "fully_quantized" and not pte_path.is_file():
        pte_path.parent.mkdir(exist_ok=True)
        pte_path.write_bytes((LAYER / "model.pte").read_bytes())
    pte = pte_path.read_bytes()
    digest = sha256(pte).hexdigest()
    if digest != report["pte_sha256"]:
        raise ValueError(f"PTE does not match the published {variant} conversion")
    quantized_input = variant == "lower_accuracy_int8"
    network.pop("quantized_inputs", None)
    if quantized_input:
        network["quantized_inputs"] = [0]
    network.update(variant="lower_accuracy" if quantized_input else variant,
                   pte=relative_pte, graph=f"{cache}/model.pt2",
                   safetensors=f"{cache}/model.safetensors")
    network["quantization"]["error"]["evidence"] = f"model/evidence/{variant}.json"
    settings = {"network": network}
    errors = list(validation_errors(settings, validator()))
    if errors:
        raise ValueError("\n".join(errors))
    provenance = cache_provenance(PROJECT, network)
    solution_file = PROJECT / "retinaface.csolution.yml"
    solution = yaml.safe_load(solution_file.read_text(encoding="utf-8"))["solution"]
    version, pack = executorch_pack(solution, ROOT)
    runtime, operators = components(pte, pack)
    config_text = yaml.safe_dump(settings, sort_keys=False)
    if not network["flash_ospi"] or len(pte) > network["ospi"]["size"]:
        raise ValueError("Expected a PTE that fits the OSPI partition")
    solution_data = model_inputs_record(solution_file, PROJECT, network, CONFIG)
    files = {
        LAYER / "model_pte.c": c_array(pte, network),
        LAYER / "model_pte.h": header(network, pte, {}),
        LAYER / "ai_layer.clayer.yml": clayer(network, runtime, operators, version, pack=pack),
        pte_path.with_name("generation.json"): json.dumps({
            "project": "projects/retinaface/retinaface.cproject.yml",
            "config_sha256": sha256(config_text.encode("utf-8")).hexdigest(),
            "pte_sha256": digest,
            **provenance,
            "assets": {},
            "flash_ospi": True,
            "extract_delegate_segments": False,
            "alloc_graph_input": False,
            **({"quantized_inputs": [0]} if quantized_input else {}),
            "delegates": 1,
            "operators": operators,
            "pte_bytes": len(pte),
        }, indent=2) + "\n",
        CONFIG: config_text,
    }
    for path, content in files.items():
        path.write_text(content, encoding="utf-8", newline="\n")
    solution_file.write_bytes(solution_data)
    print(f"Selected {variant}, {len(pte)} PTE bytes, SHA256 {digest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=PUBLISHED)
    select(parser.parse_args().variant)


if __name__ == "__main__":
    main()
