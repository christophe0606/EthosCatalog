# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Original and fixed-range affine forms of the SDS audio inversion network."""

import torch
import torchao.quantization.pt2e.quantize_pt2e  # Registers the Q/DQ operators.

FRAME_SAMPLES = 80
SHAPE = (1, 1, FRAME_SAMPLES, 1)
SCALE = 1 / 127
INPUT_ZERO_POINT = 0
OUTPUT_ZERO_POINT = -128
INT8_MIN, INT8_MAX = -128, 127
QD = torch.ops.quantized_decomposed


class Invert(torch.nn.Module):
    def forward(self, x):
        return 1.0 - x


class QuantizedInvert(torch.nn.Module):
    def __init__(self):
        super().__init__()
        # One exact broadcast operand. Its affine parameters are those of the output.
        self.register_buffer("one", torch.full((1, 1, 1, 1), -1, dtype=torch.int8))

    def forward(self, codes):
        one = QD.dequantize_per_tensor.default(
            self.one, SCALE, OUTPUT_ZERO_POINT, INT8_MIN, INT8_MAX, torch.int8
        )
        x = QD.dequantize_per_tensor.default(
            codes, SCALE, INPUT_ZERO_POINT, INT8_MIN, INT8_MAX, torch.int8
        )
        return QD.quantize_per_tensor.default(
            one - x, SCALE, OUTPUT_ZERO_POINT, INT8_MIN, INT8_MAX, torch.int8
        )
