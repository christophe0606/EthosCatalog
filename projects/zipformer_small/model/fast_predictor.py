# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Fold Zipformer's predictor padding and row quantization into its embedding."""

import torch


def use_quantized_padding_row(program):
    """Gather quantized rows with a dedicated row for all negative token IDs."""
    module = program.module(check_guards=False)
    graph = module.graph
    nodes = {node.name: node for node in graph.nodes}
    tokens = nodes["tokens"]
    clamp = nodes["clamp"]
    indices = nodes["reshape"]
    gather = nodes["index_select"]
    rows = nodes["reshape_1"]
    zero = nodes["full"]
    valid = nodes["ge"]
    expanded = nodes["unsqueeze"]
    mask = nodes["mul"]
    quantize = nodes["quantize_per_tensor"]
    dequantize = nodes["dequantize_per_tensor"]
    embedding_node = gather.args[0]
    if (
        clamp.target != torch.ops.aten.clamp.default
        or clamp.args != (tokens, 0)
        or indices.args[0] != clamp
        or gather.target != torch.ops.aten.index_select.default
        or gather.args != (embedding_node, 0, indices)
        or embedding_node.op != "get_attr"
        or tuple(embedding_node.users) != (gather,)
        or rows.args[0] != gather
        or zero.target != torch.ops.aten.full.default
        or zero.args != ([1], 0.0)
        or valid.target != torch.ops.aten.ge.Tensor
        or valid.args != (tokens, zero)
        or expanded.target != torch.ops.aten.unsqueeze.default
        or expanded.args != (valid, -1)
        or mask.target != torch.ops.aten.mul.Tensor
        or mask.args != (rows, expanded)
        or quantize.target != torch.ops.quantized_decomposed.quantize_per_tensor.default
        or quantize.args[0] != mask
        or dequantize.args != (quantize, *quantize.args[1:])
    ):
        raise ValueError("Unexpected quantized Zipformer predictor embedding graph")

    # Negative tokens previously gathered row zero and masked it out. Reserve a
    # separate zero row so token zero retains its learned embedding.
    embedding = module.get_parameter(embedding_node.target).detach()
    padded = torch.cat((torch.zeros_like(embedding[:1]), embedding))
    module.register_buffer("embedding_with_padding", quantize.target(padded, *quantize.args[1:]))
    clamp.args = (tokens, -1)
    with graph.inserting_before(indices):
        shifted = graph.call_function(torch.ops.aten.add.Scalar, (clamp, 1))
    indices.replace_input_with(clamp, shifted)
    with graph.inserting_before(gather):
        table = graph.get_attr("embedding_with_padding")
    gather.replace_input_with(embedding_node, table)
    dequantize.replace_input_with(quantize, rows)
    graph.eliminate_dead_code()
    graph.lint()
    module.recompile()
    delattr(module, embedding_node.target)
    return torch.export.export(module, program.example_inputs[0])
