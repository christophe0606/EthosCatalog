# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Represent width-one encoder convolutions as time-major projections."""

from torch import nn


class TimeMajorProjection(nn.Module):
    def __init__(self, convolution):
        super().__init__()
        self.linear = nn.Linear(convolution.in_channels, convolution.out_channels,
                                bias=convolution.bias is not None,
                                device=convolution.weight.device, dtype=convolution.weight.dtype)
        self.linear.weight = nn.Parameter(convolution.weight.detach().squeeze(-1).clone(),
                                          requires_grad=convolution.weight.requires_grad)
        self.linear.bias = convolution.bias

    def forward(self, features):
        return self.linear(features.transpose(1, 2)).transpose(1, 2)


def use_time_major_pointwise(encoder):
    changed = 0
    for parent in list(encoder.modules()):
        for name, child in list(parent.named_children()):
            if (isinstance(child, nn.Conv1d) and child.kernel_size == (1,) and child.groups == 1
                    and child.stride == (1,) and child.dilation == (1,) and child.padding == (0,)):
                setattr(parent, name, TimeMajorProjection(child).train(child.training))
                changed += 1
    return changed
