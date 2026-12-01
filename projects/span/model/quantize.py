#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Calibrate and inspect a fixed-shape SPAN ExecuTorch export for Ethos-U85."""

import argparse
from collections import Counter
import faulthandler
import json
import math
from pathlib import Path
import re
import sys
import tempfile
import time

import numpy as np
from PIL import Image
import torch

from model import INPUT_EDGES, MODEL_DIR, load_model

PROJECT = MODEL_DIR.parent
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

from create_ai_layer import export_model
from project_config import DEFAULT_SOLUTION, selected_project
from quantized_model import compile_spec, save_quantized_program

VELA = {"ini": "../../.cmsis/ensemble_vela.ini", "system_config": "Ethos_U85_SRAM_OSPI",
        "memory_mode": "Shared_Sram"}


def load_fixture(path, scale, input_edge):
    """Return float32 NCHW LR and uint8 NCHW HR from the same square RGB crop."""
    output_edge = scale * input_edge
    with Image.open(path) as source:
        image = source.convert("RGB")
    width, height = image.size
    if min(width, height) < output_edge:
        raise ValueError(f"{path} is smaller than the requested {output_edge}px reference")
    left = (width - output_edge) // 2
    top = (height - output_edge) // 2
    high = image.crop((left, top, left + output_edge, top + output_edge))
    low = high.resize((input_edge, input_edge), Image.Resampling.BICUBIC)
    lr = torch.from_numpy(np.array(low)).permute(2, 0, 1).contiguous().unsqueeze(0)
    hr = torch.from_numpy(np.array(high)).permute(2, 0, 1).contiguous().unsqueeze(0)
    return lr.to(torch.float32) / 255, hr


def fixture_inputs(split, scale, input_edge):
    paths = sorted((MODEL_DIR / "fixtures" / split).glob("*.png"))
    if not paths:
        raise ValueError(f"No PNG inputs in fixtures/{split}")
    return [(path.stem, *load_fixture(path, scale, input_edge)) for path in paths]


def fixture_tiles(split, scale, input_edge, tile_edge):
    model = load_model(scale)
    tiles = []
    for name, low, _ in fixture_inputs(split, scale, input_edge):
        padded = model.check_image_size(low)
        last = padded.shape[-1] - tile_edge
        center = (last // 18) * 9
        for row, column in ((0, 0), (center, center), (last, last)):
            tile = padded[:, :, row:row + tile_edge, column:column + tile_edge].contiguous()
            tiles.append((f"{name}_{row}_{column}", tile, None))
    return tiles


def _psnr(mse):
    return -10 * math.log10(mse) if mse > 0 else None


def _rgb_unit(values):
    return values.clamp(0, 1).mul(255).round().div(255)


def compare_outputs(quantized, reference, ground_truth):
    if not torch.isfinite(quantized).all():
        raise ValueError("Quantized output is nonfinite")
    difference = quantized - reference
    report = {"max_absolute_float_error": float(difference.abs().max()),
              "float_rmse": float(difference.square().mean().sqrt()),
              "quantized_vs_float_rgb_psnr_db": _psnr(float(
                  (_rgb_unit(quantized) - _rgb_unit(reference)).square().mean()))}
    if ground_truth is not None:
        truth = ground_truth.to(torch.float32) / 255
        report["float_rgb_psnr_db"] = _psnr(float((_rgb_unit(reference) - truth).square().mean()))
        report["quantized_rgb_psnr_db"] = _psnr(float((_rgb_unit(quantized) - truth).square().mean()))
    return report


def quantize_program(spec, scale, example, calibration, *, portable=False, serial=False, composable=True,
                     activation_bits=8, convolutions_only=False, safe_esa=False):
    from executorch.backends.arm.quantizer import (
        EthosUQuantizer, get_symmetric_a16w8_quantization_config, get_symmetric_quantization_config,
    )
    from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

    model = load_model(scale)
    candidate = (load_model(scale, portable=portable, serial_attention=serial, safe_esa=safe_esa)
                 if portable or serial or safe_esa else model)
    variant = "serial attention" if serial else "portable windows" if portable else "original"
    print(f"Exporting SPAN inference graph with {variant}", flush=True)
    exported = torch.export.export(candidate, (example,)).module(check_guards=False)
    atol, rtol = (2e-5, 1e-5) if portable or serial else (0, 0)
    torch.testing.assert_close(exported(example), model(example), atol=atol, rtol=rtol)
    config = (get_symmetric_a16w8_quantization_config(is_per_channel=True, epsilon=2**-24)
              if activation_bits == 16 else get_symmetric_quantization_config(is_per_channel=True))
    quantizer = EthosUQuantizer(spec, use_composable_quantizer=composable)
    if convolutions_only:
        quantizer.set_module_type(torch.nn.Conv2d, config)
    else:
        quantizer.set_global(config)
    print(f"Preparing {activation_bits}-bit calibration", flush=True)
    prepared = prepare_pt2e(exported, quantizer)
    for name, sample, _ in calibration:
        prepared(sample)
        print(f"Calibrated {name}", flush=True)
    print("Converting calibrated observers", flush=True)
    return model, convert_pt2e(prepared, fold_quantize=True)


def lower_program(program, spec, output, stem, report):
    from executorch.exir._serialize._program import deserialize_pte_binary

    def inspect(edge):
        graph = edge.exported_program().graph
        report["edge_calls"] = dict(Counter(str(node.target) for node in graph.nodes
                                            if node.op == "call_function"))
        planned = sorted(((node.meta["val"].numel() * node.meta["val"].element_size(),
                           node.name) for node in graph.nodes
                          if isinstance(node.meta.get("val"), torch.Tensor)), reverse=True)
        report["largest_edge_tensors_bytes"] = planned[:10]
        (output / f"{stem}.edge.txt").write_text(str(graph), encoding="utf-8")

    print("Partitioning and lowering through ExecuTorch and Vela", flush=True)
    pte, delegates = export_model(program, spec, inspection_callback=inspect)
    method = deserialize_pte_binary(pte).program.execution_plan[0]
    report["delegates"] = delegates
    report["activation_arenas_bytes"] = method.non_const_buffer_sizes[1:]
    report["cpu_ops"] = [f"{op.name}.{op.overload}" for op in method.operators]
    report["pte_bytes"] = len(pte)
    (output / f"{stem}.pte").write_bytes(pte)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scale", type=int, choices=INPUT_EDGES)
    parser.add_argument("--input-edge", type=int)
    parser.add_argument("--tile-edge", type=int, help="compile for a smaller aligned tile of the source frame")
    parser.add_argument("--activation-bits", type=int, choices=(8, 16), default=8)
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--probe-synthetic", action="store_true",
                        help="use one synthetic input for compiler diagnosis only")
    parser.add_argument("--lower", action="store_true")
    parser.add_argument("--portable-windows", action="store_true")
    parser.add_argument("--serial-attention", action="store_true")
    parser.add_argument("--legacy-quantizer", action="store_true")
    parser.add_argument("--convolutions-only", action="store_true",
                        help="retain floating-point attention and normalization")
    parser.add_argument("--safe-esa", action="store_true", help="retain the shared ESA conv1 in float")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--solution", type=Path)
    parser.add_argument("--project")
    args = parser.parse_args()
    project_network = None
    if args.solution or args.project:
        if (args.scale or args.input_edge or args.tile_edge or args.output or args.probe_synthetic or args.lower
                or args.portable_windows or args.serial_attention or args.legacy_quantizer or args.convolutions_only
                or args.activation_bits != 8 or args.safe_esa):
            parser.error("Select either the configured project or explicit diagnostic options")
        _, solution, project, _, project_network = selected_project(args.solution or DEFAULT_SOLUTION, args.project)
        if project.parent != PROJECT or "graph" not in project_network:
            parser.error("This quantizer belongs to the single-method SPAN project configuration")
        graph = Path(project_network["graph"])
        match = re.fullmatch(r"span_x([23])_lr([0-9]+)_serial_legacy_tile21_a16_conv(_safe_esa)?", graph.stem)
        if not match:
            parser.error("The configured cache name must identify the scale and 21-pixel tile policy")
        args.scale, args.input_edge = int(match[1]), int(match[2])
        args.tile_edge, args.activation_bits = 21, 16
        args.serial_attention = args.legacy_quantizer = args.convolutions_only = True
        args.safe_esa = bool(match[3])
        args.output = (PROJECT / graph).parent
    else:
        if args.scale is None or args.input_edge is None:
            parser.error("Diagnostic export requires --scale and --input-edge")
        if args.output is None:
            args.output = MODEL_DIR / "diagnostics"
        solution = {"mlops": {"npu": {"type": "Ethos-U85", "macs": 256}}}
    if args.input_edge < 16 or (not args.probe_synthetic and args.input_edge not in INPUT_EDGES[args.scale]):
        parser.error("Provide a supported frame edge, or use --probe-synthetic with an edge of at least 16")
    if args.tile_edge is not None and (args.probe_synthetic or args.tile_edge < 21 or args.tile_edge % 9 != 3
                                       or args.tile_edge >= args.input_edge):
        parser.error("Choose a SPAN-aligned tile edge at least 21 pixels and smaller than the fixture frame")
    if args.safe_esa and not args.convolutions_only:
        parser.error("The float ESA projection requires type-based convolution quantization")
    torch.set_num_threads(args.threads)
    tempfile.tempdir = str(ROOT / "tmp")
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    project_dir = PROJECT
    stem = f"span_x{args.scale}_lr{args.input_edge}"
    stem += "_probe" if args.probe_synthetic else ""
    stem += "_portable" if args.portable_windows else ""
    stem += "_serial" if args.serial_attention else ""
    stem += "_legacy" if args.legacy_quantizer else ""
    stem += f"_tile{args.tile_edge}" if args.tile_edge else ""
    stem += f"_a{args.activation_bits}" if args.activation_bits != 8 else ""
    stem += "_conv" if args.convolutions_only else ""
    stem += "_safe_esa" if args.safe_esa else ""
    network = {"model": "model/model.py", "quantize": "model/quantize.py",
               "graph": args.output / f"{stem}.pt2", "safetensors": args.output / f"{stem}.safetensors",
               "vela": VELA}
    if project_network is not None:
        network = project_network
    spec = compile_spec(solution, project_dir, network)
    report = {"scale": args.scale, "input_edge": args.input_edge,
              "output_edge": args.scale * args.input_edge, "synthetic_probe": args.probe_synthetic,
              "portable_windows": args.portable_windows, "serial_attention": args.serial_attention,
              "legacy_quantizer": args.legacy_quantizer, "tile_edge": args.tile_edge,
              "activation_bits": args.activation_bits, "convolutions_only": args.convolutions_only,
              "safe_esa": args.safe_esa}
    start = time.monotonic()
    faulthandler.dump_traceback_later(120, repeat=True)
    try:
        if args.probe_synthetic:
            source = torch.rand(1, 3, args.input_edge, args.input_edge,
                                generator=torch.Generator().manual_seed(467))
            calibration = holdout = [("synthetic", source, None)]
        elif args.tile_edge:
            calibration = fixture_tiles("calibration", args.scale, args.input_edge, args.tile_edge)
            holdout = fixture_tiles("holdout", args.scale, args.input_edge, args.tile_edge)
        else:
            calibration = fixture_inputs("calibration", args.scale, args.input_edge)
            holdout = fixture_inputs("holdout", args.scale, args.input_edge)
        report["calibration"] = [name for name, _, _ in calibration]
        example = calibration[0][1]
        with torch.no_grad():
            model, quantized = quantize_program(spec, args.scale, example, calibration,
                                                portable=args.portable_windows, serial=args.serial_attention,
                                                composable=not args.legacy_quantizer,
                                                activation_bits=args.activation_bits,
                                                convolutions_only=args.convolutions_only, safe_esa=args.safe_esa)
            report["holdout"] = {name: compare_outputs(quantized(sample), model(sample), truth)
                                 for name, sample, truth in holdout}
            print("Exporting calibrated graph", flush=True)
            program = torch.export.export(quantized, (example,))
        save_quantized_program(program, spec.target, project_dir, network)
        report["status"] = "quantized_before_vela"
        if args.lower:
            lower_program(program, spec, args.output, stem, report)
            report["status"] = "lowered"
    except Exception as error:
        report["error"] = f"{type(error).__name__}: {error}"
        raise
    finally:
        faulthandler.cancel_dump_traceback_later()
        report["elapsed_seconds"] = time.monotonic() - start
        (args.output / f"{stem}.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
