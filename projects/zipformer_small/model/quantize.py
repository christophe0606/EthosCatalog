# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Calibrate and export Zipformer-small from the pinned Icefall checkpoint."""

import argparse
import copy
import json
from pathlib import Path
import sys

import sentencepiece
import torch
from torch import nn

from fast_predictor import use_quantized_padding_row
from model import MODEL_DIR, example_inputs, load_model
from pointwise import use_time_major_pointwise
from portability import promote_integer_reciprocals
from speech import CALIBRATION, HOLDOUT, load_clips, load_transcripts
from validate import compare, decode

PROJECT = MODEL_DIR.parent
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

from project_config import DEFAULT_SOLUTION, selected_project
from quantized_model import compile_spec, load_quantized_program, method_configs, save_quantized_program

VARIANTS = ("fully_accurate", "lower_accuracy", "fully_quantized")
FAST_PREDICTOR = Path("model/exports/fast_predictor/predictor.pt2")


def make_quantizer(spec, variant):
    from executorch.backends.arm.quantizer import (
        EthosUQuantizer,
        get_symmetric_a16w8_quantization_config,
        get_symmetric_quantization_config,
    )

    a8w8 = get_symmetric_quantization_config(is_per_channel=True)
    a16w8 = get_symmetric_a16w8_quantization_config(is_per_channel=True, epsilon=2**-24)
    quantizer = EthosUQuantizer(spec)
    if variant == "fully_accurate":
        # ExecuTorch lowers quantized cumsum through a convolution of ones.
        # Its synthesized weight uses the activation dtype, which is invalid
        # for the TOSA int16-activation convolution contract.
        return quantizer.set_global(a16w8).set_node_target(torch.ops.aten.cumsum.default, None)
    quantizer.set_global(a8w8)
    if variant == "lower_accuracy":
        quantizer.set_module_type(nn.Linear, a16w8)
    return quantizer


def save_programs(model, examples, calibration, configs, spec, variant):
    from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

    class Calibration:
        def __init__(self):
            self.samples = {name: [] for name in model}

        def __call__(self, name, *inputs):
            self.samples[name].append(inputs)
            return model[name](*inputs)

    observer_inputs = Calibration()
    for sequence in calibration:
        decode(model, sequence, model["encoder"].initial_state(), call=observer_inputs)

    programs = {}
    for name, module in model.items():
        print(f"Exporting and calibrating {variant}/{name}", flush=True)
        example = examples[name]
        raw = torch.export.export(module, example, strict=False)
        prepared = prepare_pt2e(raw.module(check_guards=False), make_quantizer(spec, variant))
        for inputs in observer_inputs.samples.pop(name):
            prepared(*inputs)
        converted = convert_pt2e(prepared, fold_quantize=True)
        program = torch.export.export(converted, example)
        if name == "encoder":
            print(f"Made {promote_integer_reciprocals(program)} reciprocal promotions explicit", flush=True)
        config = configs[name]
        if name == "predictor" and Path(config["graph"]) == FAST_PREDICTOR:
            program = use_quantized_padding_row(program)
        save_quantized_program(program, spec.target, PROJECT, config)
        programs[name] = program
    return programs


def regenerate_fast_predictor(config, spec):
    baseline = Path("model/exports/fully_quantized/predictor.pt2")
    program = load_quantized_program(spec.target, PROJECT, {
        **config,
        "graph": baseline,
        "safetensors": baseline.with_suffix(".safetensors"),
    })
    save_quantized_program(use_quantized_padding_row(program), spec.target, PROJECT, {
        **config,
        "graph": FAST_PREDICTOR,
        "safetensors": FAST_PREDICTOR.with_suffix(".safetensors"),
    })
    print(f"Saved the optimized A8 predictor to {FAST_PREDICTOR}", flush=True)


def lower_programs(programs, configs, spec, output):
    from create_ai_layer import export_model
    from executorch.exir._serialize._program import deserialize_pte_binary

    delegate_counts = {}

    def inspect(edge):
        for name in edge.methods:
            delegate_counts[name] = sum(
                node.op == "call_function" and "executorch_call_delegate" in str(node.target)
                for node in edge.exported_program(name).graph.nodes
            )

    cpu_methods = [name for name, config in configs.items() if not config.get("delegate", True)]
    pte, _ = export_model(programs, spec, cpu_methods=cpu_methods, inspection_callback=inspect)
    plans = deserialize_pte_binary(pte).program.execution_plan
    output.write_bytes(pte)
    return {
        "pte_size_bytes": len(pte),
        "methods": {
            plan.name: {
                "ethos_calls": delegate_counts[plan.name],
                "planned_buffers_bytes": list(plan.non_const_buffer_sizes),
                "cpu_operators": [f"{op.name}.{op.overload}" for op in plan.operators],
            }
            for plan in plans
        },
    }


@torch.no_grad()
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--solution", type=Path, default=DEFAULT_SOLUTION)
    parser.add_argument("--project", default="zipformer_small")
    parser.add_argument("--variant", choices=VARIANTS)
    parser.add_argument("--assets", type=Path, default=MODEL_DIR / "downloads")
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--time-major-pointwise", action="store_true",
                        help="Recalibrate the encoder with pointwise projections represented as Linear")
    parser.add_argument("--fast-predictor-only", action="store_true",
                        help="Regenerate the optimized predictor from the saved A8 cache")
    parser.add_argument("--lower", action="store_true")
    args = parser.parse_args()
    if args.fast_predictor_only and (args.variant or args.time_major_pointwise or args.lower):
        parser.error("--fast-predictor-only works directly on the saved A8 predictor cache")
    _, solution, project, _, network = selected_project(args.solution, args.project)
    if project.parent != PROJECT:
        parser.error("This quantizer only supports the Zipformer-small project")
    variant = args.variant or network["variant"]
    configs = method_configs(network)
    configured_layout = Path(configs["encoder"]["graph"]).parent.name == f"time_major_{variant}"
    time_major = args.time_major_pointwise or (args.variant is None and configured_layout)
    output = MODEL_DIR / "exports" / (f"time_major_{variant}" if time_major else variant)
    if args.variant is not None or args.time_major_pointwise:
        for name, config in configs.items():
            stem = (output / name).relative_to(PROJECT)
            config.update(graph=str(stem.with_suffix(".pt2")),
                          safetensors=str(stem.with_suffix(".safetensors")))
    spec = compile_spec(solution, PROJECT, network)
    torch.set_num_threads(args.threads)
    if args.fast_predictor_only:
        regenerate_fast_predictor(configs["predictor"], spec)
        return
    reference = load_model(args.assets / "pretrained.pt")
    model = reference
    if time_major:
        model = copy.deepcopy(reference)
        changed = use_time_major_pointwise(model["encoder"])
        if changed != 40:
            raise RuntimeError(f"Expected 40 width-one encoder projections, changed {changed}")
    calibration = [chunk_sequence for gain in (1.0, 0.5)
                   for chunk_sequence in load_clips(args.assets, CALIBRATION, gain=gain).values()]
    validation = load_clips(args.assets, HOLDOUT)
    programs = save_programs(model, example_inputs(model), calibration, configs, spec, variant)
    candidate = {name: program.module(check_guards=False) for name, program in programs.items()}
    tokenizer = sentencepiece.SentencePieceProcessor(model_file=str(args.assets / "bpe.model"))
    report = {
        "variant": variant,
        "time_major_pointwise": time_major,
        "calibration": {"utterances": list(CALIBRATION), "gains": [1.0, 0.5],
                        "chunks": sum(map(len, calibration))},
        "holdout": compare(candidate, reference, validation, load_transcripts(args.assets),
                           tokenizer, reference["encoder"].initial_state()),
    }
    report_path = output / "metrics.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report["holdout"], indent=2), flush=True)
    if args.lower:
        report["lowering"] = lower_programs(programs, configs, spec, output / "model.pte")
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
