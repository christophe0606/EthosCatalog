#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Export the fixed-range affine INT8 graph and generate its reference frames."""

import argparse
import math
from pathlib import Path
import sys

import torch
from executorch.backends.arm.quantizer.arm_quantizer_utils import mark_node_as_annotated
from safetensors.torch import save_file

from model import FRAME_SAMPLES, INT8_MAX, INT8_MIN, OUTPUT_ZERO_POINT, SCALE, SHAPE, Invert, QuantizedInvert

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts"))
from project_config import selected_project
from quantized_model import compile_spec, save_quantized_program


def fixture_frames():
    """Return post-DC 800 Hz frames at 8 kHz, with eight periods per frame."""
    pcm_scale = 1 << 15
    pcm_amplitude = pcm_scale - 1 - round(0.1 * pcm_scale)
    half_periods = {
        "sine": [math.cos(2 * math.pi * i / 10) for i in range(5)],
        "triangle": [1 - 4 * i / 10 for i in range(5)],
        "square": [1.0] * 5,
    }
    frames = {}
    for name, half in half_periods.items():
        codes = [round(pcm_amplitude * x) for x in half]
        frames[name] = torch.tensor((codes + [-x for x in codes]) * 8, dtype=torch.float64).reshape(SHAPE) / pcm_scale
    return frames


def input_codes(samples):
    return (samples / SCALE).round().clamp(-127, 127).to(torch.int8)


def output_codes(codes):
    # Derive from y = 1 - x and the two affine endpoints in integer units.
    return (-1 - codes.to(torch.int16)).clamp(INT8_MIN, INT8_MAX).to(torch.int8)


def recorder_codes(codes):
    # The fractional part is a multiple of 1/127, so ties cannot occur.
    positive = codes.to(torch.int32) - OUTPUT_ZERO_POINT
    return ((positive * 16384 + 63) // 127).clamp(max=32767).to(torch.int16)


def all_input_frames():
    """Cover the entire int8 code space in fixed-size frames."""
    codes = torch.arange(INT8_MIN, INT8_MAX + 1, dtype=torch.int16).to(torch.int8)
    padding = -codes.numel() % FRAME_SAMPLES
    return torch.cat((codes, codes[:padding])).reshape(-1, *SHAPE)


def save_fixtures(path, fixtures):
    """Store contiguous model inputs and independent references for benchmarking."""
    tensors = {}
    for name, frame in fixtures.items():
        inputs = input_codes(frame)
        outputs = output_codes(inputs)
        tensors.update({
            f"{name}.input_int8": inputs,
            f"{name}.expected_int8": outputs,
            f"{name}.reference_float64": Invert()(frame),
            f"{name}.expected_recorder_int16": recorder_codes(outputs),
        })
    save_file(tensors, path)


def verify(program, fixtures):
    """Check integer results and bound the quantization error against 1 - x."""
    model = program.module()
    for codes in all_input_frames():
        torch.testing.assert_close(model(codes), output_codes(codes), atol=0, rtol=0)

    sweep = torch.linspace(-1, 1, 128 * FRAME_SAMPLES, dtype=torch.float64).split(FRAME_SAMPLES)
    groups = {name: [frame] for name, frame in fixtures.items()}
    groups["dense sweep"] = [frame.reshape(SHAPE) for frame in sweep]
    groups["endpoints and zero"] = [torch.tensor([x], dtype=torch.float64).expand(SHAPE) for x in (-1, 0, 1)]
    groups["residual DC"] = [fixtures["sine"] + 0.02, fixtures["triangle"] - 0.02]
    for name, frames in groups.items():
        errors = []
        recorder_errors = []
        for samples in frames:
            codes = input_codes(samples)
            actual = model(codes)
            torch.testing.assert_close(actual, output_codes(codes), atol=0, rtol=0)
            reference = Invert()(samples)
            errors.append(((actual.to(torch.float64) - OUTPUT_ZERO_POINT) * SCALE - reference).abs())
            recorder_errors.append((recorder_codes(actual).to(torch.float64) / 16384 - reference).abs())
        error = torch.cat(errors)
        recorder_error = torch.cat(recorder_errors)
        assert error.max() <= SCALE / 2 + 1e-12
        assert recorder_error.max() <= SCALE / 2 + 1 / 16384 + 1e-12
        print(f"{name}: {error.numel()} samples, max/mean abs {error.max():.10g}/{error.mean():.10g}; "
              f"recorder max abs {recorder_error.max():.10g}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--solution", type=Path)
    parser.add_argument("--project", default="template_sds_audio")
    args = parser.parse_args()
    solution, _, project, _, network = selected_project(args.solution, args.project)
    project_dir = Path(__file__).resolve().parents[1]
    if project.parent != project_dir:
        parser.error("Select the template_sds_audio project")
    spec = compile_spec(solution)
    fixtures = fixture_frames()
    program = torch.export.export(QuantizedInvert().eval(), (input_codes(fixtures["sine"]),))
    # The Q/DQ region is explicitly quantified. Identify its subtraction for
    # the Arm INT-only partitioner, which consumes the standard PT2E marker.
    (sub,) = (node for node in program.graph.nodes if node.target == torch.ops.aten.sub.Tensor)
    mark_node_as_annotated(sub)
    verify(program, fixtures)
    save_quantized_program(program, spec.target, project_dir, network)
    save_fixtures(project_dir / "model/benchmark_frames.safetensors", fixtures)


if __name__ == "__main__":
    main()
