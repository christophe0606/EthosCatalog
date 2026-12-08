# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Preserve PyTorch integer-to-float promotion during Arm lowering."""

import torch


def promote_integer_reciprocals(program):
    """Make streaming pooling's reciprocal promotion explicit before TOSA."""
    graph = program.graph
    casts = 0
    for node in list(graph.nodes):
        if node.op != "call_function" or node.target != torch.ops.aten.reciprocal.default:
            continue
        operand = node.args[0]
        if operand.meta["val"].is_floating_point():
            continue
        dtype = node.meta["val"].dtype
        with graph.inserting_before(node):
            promoted = graph.call_function(torch.ops.aten._to_copy.default, (operand,), {"dtype": dtype})
        promoted.meta["val"] = operand.meta["val"].to(dtype=dtype)
        for key in ("stack_trace", "nn_module_stack", "source_fn_stack"):
            if key in node.meta:
                promoted.meta[key] = node.meta[key]
        node.replace_input_with(operand, promoted)
        casts += 1
    if casts:
        graph.lint()
        program.graph_module.recompile()
        program.validate()
    return casts
