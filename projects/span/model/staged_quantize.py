#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0 AND CC-BY-NC-4.0
"""Export the original SPAN block sequence as separately compiled PTE methods."""

import argparse
import json
from pathlib import Path
import re
import tempfile

import torch
from torch import nn
from executorch.backends.arm.quantizer import EthosUQuantizer, get_symmetric_a16w8_quantization_config
from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

from inspect_pte import inspect_pte
from portable_windows import WindowAttention
from quantize import (PROJECT, ROOT, VELA, compare_outputs, compile_spec, export_model,
                      fixture_tiles, load_model, save_quantized_program)
from project_config import DEFAULT_SOLUTION, selected_project


class Stem(nn.Module):
    def __init__(self, model):
        super().__init__()
        self.conv = model.conv_first
        self.register_buffer("mean", model.mean)
        self.img_range = model.img_range

    def forward(self, image):
        return self.conv((image - self.mean) * self.img_range)


class Tail(nn.Module):
    def __init__(self, model):
        super().__init__()
        self.conv = model.conv_after_body
        self.upsample = model.upsample
        self.register_buffer("mean", model.mean)
        self.img_range = model.img_range

    def forward(self, features, shallow):
        return self.upsample(self.conv(features) + shallow) / self.img_range + self.mean


def stages(model):
    """Preserve SPAN's pixelshuffledirect execution order and shallow residual."""
    return {"stem": Stem(model), **{f"sptb_{index}": stage for index, stage in enumerate(model.layers)},
            "tail": Tail(model)}


def run_stage(name, function, state):
    if name == "tail":
        return function(*state)
    output = function(state[0])
    return output, output if name == "stem" else state[1]


def compile_stage(spec, stage, samples, *, delegated_attention=False):
    graph = torch.export.export(stage, samples[0]).module(check_guards=False)
    config = get_symmetric_a16w8_quantization_config(is_per_channel=True, epsilon=2**-24)
    quantizer = EthosUQuantizer(spec, use_composable_quantizer=False)
    quantizer.set_module_type(nn.Conv2d, config)
    if delegated_attention:
        quantizer.set_module_type(WindowAttention, config)
    prepared = prepare_pt2e(graph, quantizer)
    for sample in samples:
        prepared(*sample)
    quantized = convert_pt2e(prepared, fold_quantize=True)
    return quantized, torch.export.export(quantized, samples[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scale", choices=(2, 3), type=int)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--limit-stages", choices=range(1, 9), type=int, default=8,
                        help="emit a prefix solely to diagnose lowering and memory")
    parser.add_argument("--solution", type=Path)
    parser.add_argument("--project")
    parser.add_argument("--delegate-attention", action="store_true",
                        help="quantize each attention window as well as convolutions")
    parser.add_argument("--safe-esa", action="store_true", help="retain the shared ESA conv1 in float")
    parser.add_argument("--extract-delegate-segments", action="store_true",
                        help="emit a segmented PTE for SRAM staging of the Program metadata")
    args = parser.parse_args()
    project_caches = None
    if args.solution or args.project:
        if (args.scale or args.output or args.limit_stages != 8 or args.delegate_attention or
                args.safe_esa or args.extract_delegate_segments):
            parser.error("Select either the configured project or an explicit diagnostic export")
        _, solution, project, _, network = selected_project(args.solution or DEFAULT_SOLUTION, args.project)
        if project.parent != PROJECT:
            parser.error("This quantizer belongs to the SPAN project")
        project_caches = network["methods"]
        first_graph = Path(project_caches["stem"]["graph"])
        match = re.fullmatch(r"span_x([23])_tile21_staged_([1-8])(_attention)?(_safe_esa)?_stem", first_graph.stem)
        if not match or int(match[2]) != len(project_caches):
            parser.error("The configured cache names must identify the scale and staged method count")
        args.scale, args.limit_stages = int(match[1]), int(match[2])
        args.delegate_attention, args.safe_esa = bool(match[3]), bool(match[4])
        args.output = (PROJECT / first_graph).parent
    else:
        if args.scale is None or args.output is None:
            parser.error("An explicit diagnostic export requires --scale and --output")
        solution = {"mlops": {"npu": {"type": "Ethos-U85", "macs": 256}}}
        network = {"vela": VELA}
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    tempfile.tempdir = str(ROOT / "tmp")
    torch.set_num_threads(2)
    edge = 160 if args.scale == 2 else 107
    tag = f"span_x{args.scale}_tile21_staged_{args.limit_stages}"
    if args.delegate_attention:
        tag += "_attention"
    if args.safe_esa:
        tag += "_safe_esa"
    spec = compile_spec(solution, PROJECT, network)
    model = load_model(args.scale, serial_attention=True, delegated_attention=args.delegate_attention,
                       safe_esa=args.safe_esa)
    original = load_model(args.scale)
    parts = stages(model)
    selected_parts = list(parts.items())[:args.limit_stages]
    if project_caches is not None and set(project_caches) != {name for name, _ in selected_parts}:
        parser.error("The configured methods must cover a contiguous prefix of the SPAN stages")
    fixtures = fixture_tiles("calibration", args.scale, edge, 21)
    holdout = fixture_tiles("holdout", args.scale, edge, 21)
    calibrate = [(image,) for _, image, _ in fixtures]
    validation = [(image,) for _, image, _ in holdout]
    exported = {}
    report = {"scale": args.scale, "tile_edge": 21,
              "delegated_attention": args.delegate_attention, "safe_esa": args.safe_esa,
              "extract_delegate_segments": (network.get("extract_delegate_segments", False)
                                            if project_caches is not None else args.extract_delegate_segments),
              "calibration": [name for name, _, _ in fixtures], "method_nodes": {}}
    expected = args.output / f"{tag}.json"
    try:
        with torch.no_grad():
            sample = validation[0]
            expected_output = original(sample[0])
            for name, part in parts.items():
                sample = run_stage(name, part, sample)
            torch.testing.assert_close(sample, expected_output, atol=2e-5, rtol=1e-5)
            for name, stage in selected_parts:
                print(f"Calibrating {name}", flush=True)
                samples = calibrate if name == "tail" else [(state[0],) for state in calibrate]
                deployed, program = compile_stage(spec, stage, samples, delegated_attention=args.delegate_attention)
                calibrate = [run_stage(name, deployed, state) for state in calibrate]
                validation = [run_stage(name, deployed, state) for state in validation]
                cache = {"model": "model/model.py", "quantize": "model/staged_quantize.py",
                         "graph": args.output / f"{tag}_{name}.pt2",
                         "safetensors": args.output / f"{tag}_{name}.safetensors"}
                if project_caches is not None:
                    cache.update(project_caches[name])
                save_quantized_program(program, spec.target, PROJECT, cache)
                exported[name] = program
                report["method_nodes"][name] = len(list(program.graph.nodes))
                expected.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
            if args.limit_stages == len(parts):
                report["holdout"] = {name: compare_outputs(actual, original(image), None)
                                     for (name, image, _), actual in zip(holdout, validation)}
        if project_caches is None:
            print("Lowering separate named PTE methods", flush=True)
            pte, delegates = export_model(exported, spec,
                                          extract_delegate_segments=args.extract_delegate_segments)
            report.update(delegates=delegates, pte=inspect_pte(pte))
            (args.output / f"{tag}.pte").write_bytes(pte)
    except Exception as error:
        report["error"] = f"{type(error).__name__}: {error}"
        raise
    finally:
        expected.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
