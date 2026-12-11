# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Select a previously lowered Zipformer variant for building and flashing."""

import argparse
import hashlib
import json
from pathlib import Path
import sys

import yaml

from generate_test_data import generate as fixture
from model import MODEL_DIR
from speech import CALIBRATION

PROJECT = MODEL_DIR.parent
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

from create_ai_layer import c_array, clayer, components, executorch_pack, header
from project_config import catalog_root, model_inputs_record, selected_project
from quantized_model import cache_provenance, model_assets, primary_pte_path
from validate_networks import validation_errors, validator


def replace_file(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    stage = path.with_name(f".{path.name}.stage")
    try:
        stage.write_bytes(data)
        stage.replace(path)
    finally:
        stage.unlink(missing_ok=True)


def select_variant(pte_path):
    report = json.loads(pte_path.with_name("lowering.json").read_text(encoding="utf-8"))
    pte = pte_path.read_bytes()
    digest = hashlib.sha256(pte).hexdigest()
    if digest != report["pte_sha256"] or len(pte) != report["size_bytes"]:
        raise ValueError("The PTE does not match its lowering report")

    variant = report["variant"]
    if variant not in ("fully_accurate", "fully_quantized", "lower_accuracy"):
        raise ValueError(f"Unsupported Zipformer variant: {variant}")
    layout = report.get("time_major", False)
    graph_dir = (Path("model/exports") / (f"time_major_{variant}" if layout else variant))
    pte_dir = Path("ai_layer") / variant
    if layout:
        pte_dir /= "time_major"

    solution_file, solution, project_file, config_file, network = selected_project(project="zipformer_small")
    if set(report["methods"]) != set(network["methods"]):
        raise ValueError("Expected the encoder, predictor, and joiner in the lowering report")
    network.update(variant=variant, pte=(pte_dir / "model.pte").as_posix())
    for name, settings in network["methods"].items():
        stem = graph_dir / name
        settings.update(graph=stem.with_suffix(".pt2").as_posix(),
                        safetensors=stem.with_suffix(".safetensors").as_posix())
    metrics_path = graph_dir / "metrics.json"
    metrics = json.loads((PROJECT / metrics_path).read_text(encoding="utf-8"))
    holdout = metrics["holdout"]
    network["quantization"]["error"] = {
        "report": metrics_path.as_posix(),
        "metric_scope": f"pre-Vela greedy decoding of the {holdout['reference_words']}-word holdout",
        "reference_word_errors": holdout["reference_word_errors"],
        "quantized_word_errors": holdout["word_errors"],
        "identical_greedy_tokens": all(item["token_match"] for item in holdout["utterances"].values()),
        "encoder_embedding_rmse": holdout["same_input_tensor_errors"]["encoder"]["rmse"],
    }
    config = {"network": network}
    errors = list(validation_errors(config, validator()))
    if errors:
        raise ValueError("\n".join(errors))

    provenance = cache_provenance(PROJECT, network)
    expected_caches = report.get("method_caches")
    if expected_caches is not None and provenance["method_caches"] != expected_caches:
        raise ValueError("The quantized caches changed after the PTE was built")
    version, pack = executorch_pack(solution, solution_file.parent)
    runtime, operators = components(pte, pack)
    assets = model_assets(PROJECT, network, len(pte))
    model_binary = primary_pte_path(PROJECT, network)
    config_data = yaml.safe_dump(config, sort_keys=False).encode("utf-8")
    solution_data = model_inputs_record(solution_file, PROJECT, network, config_file)
    manifest = {
        "project": project_file.relative_to(catalog_root(solution_file)).as_posix(),
        "config_sha256": hashlib.sha256(config_data).hexdigest(),
        "pte_sha256": digest,
        **provenance,
        "assets": assets,
        "flash_ospi": network["flash_ospi"],
        "extract_delegate_segments": network.get("extract_delegate_segments", False),
        "delegates": sum(method["delegates"] for method in report["methods"].values()),
        "operators": operators,
        "pte_bytes": len(pte),
    }
    model_source = c_array(pte, network).encode("utf-8")
    model_header = header(network, pte, assets).encode("utf-8")
    layer = clayer(network, runtime, operators, version, pack=pack).encode("utf-8")
    test_data = fixture(PROJECT / graph_dir, MODEL_DIR / f"downloads/{CALIBRATION[0]}.wav").encode("ascii")

    replace_file(model_binary, pte)
    replace_file(model_binary.with_name("generation.json"), (json.dumps(manifest, indent=2) + "\n").encode("utf-8"))
    replace_file(PROJECT / "ai_layer/model_pte.c", model_source)
    replace_file(PROJECT / "ai_layer/model_pte.h", model_header)
    replace_file(PROJECT / "ai_layer/ai_layer.clayer.yml", layer)
    replace_file(MODEL_DIR / "model_test_data.hpp", test_data)
    replace_file(config_file, config_data)
    replace_file(solution_file, solution_data)
    print(f"Selected {variant} at {model_binary.relative_to(PROJECT).as_posix()} ({digest})")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pte", type=Path, help="PTE with its companion lowering.json")
    select_variant(parser.parse_args().pte)
