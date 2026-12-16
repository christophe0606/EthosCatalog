# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Expose staged SPAN's calibrated INT8 boundaries to the firmware."""

import torch
from executorch.exir.passes.quantize_io_pass import quantize_input, quantize_output
from torch.export.graph_signature import TensorArgument


RGB888_ENCODING = {"scale": 1 / 255, "zero_point": -128}


def _encoding(parameters):
    scale, zero_point, minimum, maximum, dtype = parameters
    if dtype != torch.int8 or (minimum, maximum) != (-128, 127):
        raise ValueError("SPAN integer interfaces require signed 8-bit quantization")
    return {"scale": scale, "zero_point": zero_point}


def encode(value, encoding):
    """Apply the calibrated signed INT8 encoding to a float fixture."""
    return torch.ops.quantized_decomposed.quantize_per_tensor.default(
        value, encoding["scale"], encoding["zero_point"], -128, 127, torch.int8,
    )


def decode(value, encoding):
    """Convert an integer output to the units of the FP32 reference."""
    return torch.ops.quantized_decomposed.dequantize_per_tensor.default(
        value, encoding["scale"], encoding["zero_point"], -128, 127, torch.int8,
    )


def export_integer_method(program, samples, incoming):
    """Remove the float interface and leave any inter-stage rescale in the graph."""
    original = program.module(check_guards=False)
    inputs = []
    quantized_samples = []
    for index, (sample, previous) in enumerate(zip(samples, incoming, strict=True)):
        parameters = None if previous is None else {
            "scale": previous["scale"], "zp": previous["zero_point"], "dtype": torch.int8,
        }
        quantization = quantize_input(program, index, parameters)
        encoding = _encoding(quantization)
        if previous is not None and encoding["zero_point"] != previous["zero_point"]:
            raise ValueError("SPAN producer and consumer disagree on the integer zero point")
        inputs.append(previous if previous is not None else encoding)
        quantized_samples.append(encode(sample, inputs[-1]))

    # Check the rewrite against the values represented by the actual input codes.
    # RGB888 decoding can differ from a float fixture near an inner rounding tie.
    expected = original(*(decode(value, params) for value, params in zip(quantized_samples, inputs, strict=True)))
    result_quantization = quantize_output(program, 0)
    encoding = _encoding(result_quantization)
    # Keep the exported signature aligned with the new integer output node.
    result = program.graph_module.graph.output_node().args[0][0]
    program.graph_signature.output_specs[0].arg = TensorArgument(name=result.name)
    program.graph_module.recompile()
    module = program.module(check_guards=False)
    torch.testing.assert_close(module(*quantized_samples), encode(expected, encoding), atol=0, rtol=0)
    return torch.export.export(module, tuple(quantized_samples)), {"inputs": inputs, "output": encoding}
