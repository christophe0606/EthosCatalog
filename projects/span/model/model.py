# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Load the pinned upstream SPAN inference model without its training dependencies."""

import ast
from functools import cache
from pathlib import Path
import sys
from types import ModuleType

import torch
import yaml


MODEL_DIR = Path(__file__).resolve().parent
UPSTREAM = MODEL_DIR / "upstream"
INPUT_EDGES = {2: (160, 320), 3: (107, 213)}


class FloatEsaProjection(torch.nn.Module):
    """Keep ESA's shared convolution outside Conv2d type-based quantization."""

    def __init__(self, convolution):
        super().__init__()
        self.weight = convolution.weight
        self.bias = convolution.bias
        self.stride = convolution.stride
        self.padding = convolution.padding
        self.dilation = convolution.dilation
        self.groups = convolution.groups

    def forward(self, value):
        return torch.nn.functional.conv2d(value, self.weight, self.bias, self.stride,
                                          self.padding, self.dilation, self.groups)


@cache
def _load_architecture(*, portable=False, serial_attention=False, rank_four_windows=False):
    path = UPSTREAM / "span_arch.py"
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    optional_imports = {"basicsr.utils.registry", "basicsr.archs.arch_util", "fvcore.nn"}
    tree.body = [node for node in tree.body
                 if not isinstance(node, ast.ImportFrom) or node.module not in optional_imports]
    span = next(node for node in tree.body if isinstance(node, ast.ClassDef) and node.name == "SPAN")
    span.decorator_list = []

    variant = "serial" if serial_attention else "portable" if portable else "upstream"
    if rank_four_windows:
        variant = "rank_four"
    name = f"ethos_catalog_span_{variant}"
    architecture = ModuleType(name)
    architecture.__file__ = str(path)
    # The pinned configurations provide an integer img_size. Initialization is
    # overwritten by the strict checkpoint load, including all learned biases.
    architecture.to_2tuple = lambda size: (size, size) if isinstance(size, int) else tuple(size)
    architecture.trunc_normal_ = torch.nn.init.trunc_normal_
    sys.modules[architecture.__name__] = architecture
    exec(compile(tree, str(path), "exec"), vars(architecture))
    if portable:
        from portable_windows import partition, reverse
        architecture.window_overlap_partition = partition
        architecture.window_overlap_reverse = reverse
    if rank_four_windows:
        from portable_windows import rank_four_attention_forward
        architecture.SPAB.forward = rank_four_attention_forward
    elif serial_attention:
        from portable_windows import serial_attention_forward
        architecture.SPAB.forward = serial_attention_forward
    return architecture


_ARCHITECTURE = _load_architecture()


def load_model(scale, *, portable=False, serial_attention=False, delegated_attention=False, safe_esa=False,
               rank_four_windows=False):
    """Load the SRx2 or SRx3 EMA weights and return an RGB NCHW float32 model."""
    if scale not in INPUT_EDGES:
        raise ValueError(f"Unsupported SPAN scale: {scale}")
    if rank_four_windows and not delegated_attention:
        raise ValueError("Rank-four windows require delegated attention")
    path = UPSTREAM / f"test_SPAN_SRx{scale}.yml"
    config = yaml.safe_load(path.read_text(encoding="utf-8"))
    options = config["network_g"]
    if options.pop("type") != "SPAN" or options["upscale"] != scale:
        raise ValueError(f"Unexpected architecture in {path}")
    weights_path = UPSTREAM / Path(config["path"]["pretrain_network_g"]).name
    checkpoint = torch.load(weights_path, map_location="cpu", weights_only=True)
    serial_attention = serial_attention or delegated_attention
    architecture = _load_architecture(portable=portable or serial_attention, serial_attention=serial_attention,
                                      rank_four_windows=rank_four_windows)
    model = architecture.SPAN(**options)
    model.load_state_dict(checkpoint["params_ema"], strict=True)
    if safe_esa:
        for layer in model.layers:
            layer.esa.conv1 = FloatEsaProjection(layer.esa.conv1)
    if delegated_attention:
        from portable_windows import WindowAttention
        with torch.no_grad():
            for block in list(model.modules()):
                if isinstance(block, architecture.SPAB):
                    bias = block.relative_position_bias_table[block.relative_position_index]
                    block.window_attention = WindowAttention(bias.permute(2, 0, 1).contiguous())
    return model.eval()
