#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0 AND CC-BY-NC-4.0
"""Export the original SPAN block sequence as separately compiled PTE methods."""

import argparse
from dataclasses import replace
from hashlib import sha256
import json
from pathlib import Path
import re
import tempfile

import torch
from torch import nn
from executorch.backends.arm.quantizer import (EthosUQuantizer, get_symmetric_a16w8_quantization_config,
                                               get_symmetric_quantization_config)
from executorch.backends.arm.quantizer.arm_quantizer_utils import NodeFinder
from torchao.quantization.pt2e import MinMaxObserver
from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

from integer_io import RGB888_ENCODING, decode, encode, export_integer_method
from inspect_pte import inspect_pte
from portable_windows import WindowAttention
from quantize import (PROJECT, ROOT, compare_outputs, compile_spec, export_model,
                      fixture_tiles, load_model, save_quantized_program)
from project_config import DEFAULT_SOLUTION, selected_project
from quantized_model import cache_provenance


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


def benchmark_output(name, state):
    values = (state if name == "tail" else state[0]).flatten()
    if not torch.isfinite(values).all():
        raise ValueError(f"Nonfinite output from benchmark fixture at {name}")
    return {"elements": values.numel(),
            "samples": values[[0, values.numel() // 2, values.numel() - 1]].tolist(),
            "minimum": float(values.min()), "maximum": float(values.max())}


def tail_quantization_step(program, image_range):
    """Return the RGB change of one INT8 code through shuffle and denormalization."""
    output, = list(program.graph.nodes)[-1].args[0]
    for operation in (torch.ops.aten.add.Tensor, torch.ops.aten.div.Tensor, torch.ops.aten.pixel_shuffle.default):
        if not isinstance(output, torch.fx.Node) or output.target != operation:
            return None
        output = output.args[0]
    if (isinstance(output, torch.fx.Node)
            and output.target == torch.ops.quantized_decomposed.dequantize_per_tensor.default
            and isinstance(output.args[1], float) and output.args[5] == torch.int8):
        return output.args[1] / image_range
    return None


class WindowLayoutRankLimit(NodeFinder):
    def find_nodes(self, model):
        # Quantized rank-five and rank-six window layout produces Vela operators
        # whose inputs must fit four dimensions (including INT32 intermediates).
        for node in model.graph.nodes:
            if node.op == "call_function" and any(
                isinstance(value, torch.Tensor) and value.ndim > 4
                for argument in (node, *node.all_input_nodes)
                if (value := argument.meta.get("val")) is not None
            ):
                yield node


def compile_stage(spec, stage, samples, *, delegated_attention=False,
                  variant="fully_accurate", safe_esa=False, rank_four_windows=False):
    graph = torch.export.export(stage, samples[0]).module(check_guards=False)
    a16 = get_symmetric_a16w8_quantization_config(is_per_channel=True, epsilon=2**-24)
    a8 = get_symmetric_quantization_config(is_per_channel=True)
    quantizer = EthosUQuantizer(spec, use_composable_quantizer=variant == "fully_quantized")
    if variant == "fully_quantized":
        # Global annotation introduces observers at many more activation sites.
        activation = replace(a8.input_activation, observer_or_fake_quant_ctr=MinMaxObserver.with_args(eps=2**-16))
        quantizer.set_global(replace(a8, input_activation=activation, output_activation=activation))
        if not rank_four_windows:
            quantizer.set_node_finder(None, WindowLayoutRankLimit())
        if safe_esa:
            quantizer.set_module_name("esa.conv1", None)
    else:
        quantizer.set_module_type(nn.Conv2d, a16 if variant == "fully_accurate" else a8)
        if delegated_attention:
            quantizer.set_module_type(WindowAttention, a16)
    prepared = prepare_pt2e(graph, quantizer)
    for sample in samples:
        prepared(*sample)
    quantized = convert_pt2e(prepared, fold_quantize=True)
    if any(node.op == "call_module" and node.target.startswith("activation_post_process")
           for node in quantized.graph.nodes):
        raise ValueError("PT2E conversion left activation observers in the inference graph")
    return quantized, torch.export.export(quantized, samples[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scale", choices=(2, 3), type=int)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--variant", choices=("fully_accurate", "lower_accuracy", "fully_quantized"),
                        help="select the A16W8, mixed A8W8/A16W8, or global A8W8 PTQ policy")
    parser.add_argument("--limit-stages", choices=range(1, 9), type=int, default=8,
                        help="emit a prefix solely to diagnose lowering and memory")
    parser.add_argument("--solution", type=Path)
    parser.add_argument("--project")
    parser.add_argument("--delegate-attention", action="store_true",
                        help="quantize each attention window as well as convolutions")
    parser.add_argument("--safe-esa", action="store_true", help="retain the shared ESA conv1 in float")
    parser.add_argument("--rank-four-windows", action="store_true",
                        help="quantize the rank-four window layout and normalization")
    parser.add_argument("--integer-io", action="store_true",
                        help="use signed INT8 tensor interfaces between named methods")
    parser.add_argument("--extract-delegate-segments", action="store_true",
                        help="emit a segmented PTE for SRAM staging of the Program metadata")
    args = parser.parse_args()
    project_caches = None
    if args.solution or args.project:
        if (args.scale or args.output or args.variant or args.limit_stages != 8 or args.delegate_attention or
                args.safe_esa or args.rank_four_windows or args.integer_io or args.extract_delegate_segments):
            parser.error("Select either the configured project or an explicit diagnostic export")
        solution_file, _, project, _, network = selected_project(args.solution or DEFAULT_SOLUTION, args.project)
        if project.parent != PROJECT:
            parser.error("This quantizer belongs to the SPAN project")
        args.variant = network["variant"]
        project_caches = network["methods"]
        first_graph = Path(project_caches["stem"]["graph"])
        match = re.fullmatch(
            r"span_x([23])_tile21_staged_([1-8])(_attention)?(_safe_esa)?"
            r"(_rank4)?(_int8io)?(_lower_accuracy|_fully_quantized)?_stem", first_graph.stem)
        if not match or int(match[2]) != len(project_caches):
            parser.error("The configured cache names must identify the scale and staged method count")
        args.scale, args.limit_stages = int(match[1]), int(match[2])
        args.delegate_attention, args.safe_esa = bool(match[3]), bool(match[4])
        args.rank_four_windows = bool(match[5])
        args.integer_io = bool(match[6])
        if (match[7] or "_fully_accurate")[1:] != args.variant:
            parser.error("The configured cache names and network variant disagree")
        args.output = (PROJECT / first_graph).parent
    else:
        if args.scale is None or args.output is None:
            parser.error("An explicit diagnostic export requires --scale and --output")
        solution_file = PROJECT / "span.csolution.yml"
        args.variant = args.variant or "fully_accurate"
    if args.rank_four_windows and (args.variant != "fully_quantized" or not args.delegate_attention):
        parser.error("--rank-four-windows requires fully_quantized and --delegate-attention")
    if args.integer_io and (not args.rank_four_windows or args.safe_esa):
        parser.error("--integer-io requires rank-four windows and a quantized ESA projection")
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    scratch = ROOT / "tmp"
    scratch.mkdir(exist_ok=True)
    tempfile.tempdir = str(scratch)
    torch.set_num_threads(2)
    edge = 160 if args.scale == 2 else 107
    tag = f"span_x{args.scale}_tile21_staged_{args.limit_stages}"
    if args.delegate_attention:
        tag += "_attention"
    if args.safe_esa:
        tag += "_safe_esa"
    if args.rank_four_windows:
        tag += "_rank4"
    if args.integer_io:
        tag += "_int8io"
    if args.variant != "fully_accurate":
        tag += f"_{args.variant}"
    spec = compile_spec(solution_file)
    model = load_model(args.scale, serial_attention=True, delegated_attention=args.delegate_attention,
                       safe_esa=args.safe_esa, rank_four_windows=args.rank_four_windows)
    original = load_model(args.scale)
    parts = stages(model)
    selected_parts = list(parts.items())[:args.limit_stages]
    if project_caches is not None and set(project_caches) != {name for name, _ in selected_parts}:
        parser.error("The configured methods must cover a contiguous prefix of the SPAN stages")
    fixtures = fixture_tiles("calibration", args.scale, edge, 21)
    holdout = fixture_tiles("holdout", args.scale, edge, 21)
    calibrate = [(image,) for _, image, _ in fixtures]
    validation = [(image,) for _, image, _ in holdout]
    integer_validation = []
    exported = {}
    saved_caches = {}
    integer_interfaces = {}
    reference_path = PROJECT / "model/benchmark_references.json"
    reference = json.loads(reference_path.read_text(encoding="utf-8"))[f"x{args.scale}"]
    fixture_id = Path(reference["fixture"]).stem
    row, column = reference["tile_corner"]
    benchmark_index = next(index for index, (name, _, _) in enumerate(holdout)
                           if name == f"{fixture_id}_{row}_{column}")
    benchmark = {key: value for key, value in reference.items() if key != "methods"}
    benchmark["methods"] = {}
    benchmark["fp32_methods"] = {}
    report = {"scale": args.scale, "tile_edge": 21, "variant": args.variant,
              "delegated_attention": args.delegate_attention, "safe_esa": args.safe_esa,
              "rank_four_windows": args.rank_four_windows,
              "extract_delegate_segments": (network.get("extract_delegate_segments", False)
                                            if project_caches is not None else args.extract_delegate_segments),
              "calibration": [name for name, _, _ in fixtures], "method_nodes": {},
              "benchmark_reference": benchmark}
    if args.integer_io:
        report["integer_interfaces"] = integer_interfaces
    expected = args.output / f"{tag}.json"
    try:
        with torch.no_grad():
            sample = validation[0]
            expected_output = original(sample[0])
            for name, part in parts.items():
                sample = run_stage(name, part, sample)
            torch.testing.assert_close(sample, expected_output, atol=2e-5, rtol=1e-5)
            reference_state = validation[benchmark_index]
            for name, part in stages(original).items():
                reference_state = run_stage(name, part, reference_state)
                benchmark["fp32_methods"][name] = benchmark_output(name, reference_state)
            for name, stage in selected_parts:
                print(f"Calibrating {name}", flush=True)
                samples = calibrate if name == "tail" else [(state[0],) for state in calibrate]
                deployed, program = compile_stage(spec, stage, samples, delegated_attention=args.delegate_attention,
                                                  variant=args.variant, safe_esa=args.safe_esa,
                                                  rank_four_windows=args.rank_four_windows)
                calibrate = [run_stage(name, deployed, state) for state in calibrate]
                validation = [run_stage(name, deployed, state) for state in validation]
                benchmark["methods"][name] = benchmark_output(name, validation[benchmark_index])
                if name == "tail" and (step := tail_quantization_step(program, stage.img_range)) is not None:
                    benchmark["tail_quantization_step"] = step
                if args.integer_io:
                    incoming = [RGB888_ENCODING] if name == "stem" else [
                        next(reversed(integer_interfaces.values()))["output"]
                    ]
                    if name == "tail":
                        incoming.append(integer_interfaces["stem"]["output"])
                    program, interface = export_integer_method(program, samples[0], incoming)
                    integer_interfaces[name] = interface
                    if name == "stem":
                        integer_validation = [(encode(image, interface["inputs"][0]),) for _, image, _ in holdout]
                    integer_stage = program.module(check_guards=False)
                    integer_validation = [run_stage(name, integer_stage, state) for state in integer_validation]
                    output = integer_validation[benchmark_index]
                    if name != "tail":
                        output = (decode(output[0], interface["output"]),)
                    else:
                        validation = [decode(output, interface["output"]) for output in integer_validation]
                        output = validation[benchmark_index]
                    benchmark["methods"][name] = benchmark_output(name, output)
                cache = {"model": "model/model.py", "quantize": "model/staged_quantize.py",
                         "graph": args.output / f"{tag}_{name}.pt2",
                         "safetensors": args.output / f"{tag}_{name}.safetensors"}
                if project_caches is not None:
                    cache.update(project_caches[name])
                save_quantized_program(program, spec.target, PROJECT, cache)
                saved_caches[name] = cache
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
            report["pte"].update(sha256=sha256(pte).hexdigest(),
                                 **cache_provenance(PROJECT, {"methods": saved_caches}))
            (args.output / f"{tag}.pte").write_bytes(pte)
    except Exception as error:
        report["error"] = f"{type(error).__name__}: {error}"
        raise
    finally:
        expected.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
