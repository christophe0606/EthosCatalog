# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0 AND CC-BY-NC-4.0
"""Tensor replacements for the upstream im2col and col2im window operations."""

import torch.nn.functional as F
import torch
from torch import nn


def partition(x, window_size, overlap_size, padding_size=0, num_head=6):
    if padding_size:
        raise ValueError("SPAN checkpoints use unpadded attention windows")
    batch, channels, _, _ = x.shape
    stride = window_size - overlap_size
    patches = x.unfold(2, window_size, stride).unfold(3, window_size, stride)
    grouped = patches.reshape(batch, num_head * 3, channels // (num_head * 3),
                              -1, window_size * window_size)
    return grouped.permute(0, 3, 1, 4, 2).contiguous()


def reverse(windows, h, w, batch_img, window_size, overlap_size, padding_size=0):
    """Overlap-add a grid by summing four disjoint checkerboard phases."""
    stride = window_size - overlap_size
    gap = 2 * stride - window_size
    if padding_size or gap < 0:
        raise ValueError("SPAN checkpoints use unpadded windows with at most half overlap")
    rows = (h - window_size) // stride + 1
    columns = (w - window_size) // stride + 1
    channels = windows.shape[2] * windows.shape[4]
    patches = windows.permute(0, 2, 4, 1, 3).reshape(batch_img, channels, rows, columns,
                                                   window_size, window_size)
    phases = []
    for start_row in range(min(rows, 2)):
        for start_column in range(min(columns, 2)):
            phase = patches[:, :, start_row::2, start_column::2]
            _, _, phase_rows, phase_columns, _, _ = phase.shape
            phase = F.pad(phase, (0, gap, 0, gap)).permute(0, 1, 2, 4, 3, 5)
            phase = phase.reshape(batch_img, channels, phase_rows * 2 * stride,
                                  phase_columns * 2 * stride)
            phase = phase[:, :, :phase_rows * 2 * stride - gap, :phase_columns * 2 * stride - gap]
            top = start_row * stride
            left = start_column * stride
            phases.append(F.pad(phase, (left, w - left - phase.shape[-1],
                                        top, h - top - phase.shape[-2])))
    return sum(phases[1:], phases[0])


def _window_attention(query, key, value, bias):
    logits = torch.bmm(query, key) + bias
    weights = torch.exp(logits - logits.amax(dim=-1, keepdim=True))
    return torch.bmm(weights, value), weights.sum(dim=-1, keepdim=True)


class WindowAttention(nn.Module):
    """Own immutable per-layer position bias and target only the score kernel for PTQ."""

    def __init__(self, bias):
        super().__init__()
        self.register_buffer("bias", bias)

    def forward(self, query, key, value):
        return _window_attention(query, key, value, self.bias)


def serial_attention_forward(block, x):
    """Run each window separately to bound the live attention score matrix."""
    # Adapted from SPAB.forward in the pinned SPAN source by Zhenyu Hu,
    # Wanjie Sun, and Zhenzhong Chen under CC BY-NC 4.0. See upstream/LICENSE.txt.
    batch, channels, height, width = x.shape
    projected = block.qkv(block.norm1(x))
    size, overlap, padding = block.window_size, block.overlap_size, block.padding_size
    windows = partition(projected, size, overlap, padding, block.num_heads)
    delegated = hasattr(block, "window_attention")
    if not delegated:
        bias = block.relative_position_bias_table[block.relative_position_index]
        bias = bias.permute(2, 0, 1).contiguous()
    flattened = windows.flatten(0, 1)
    numerators, denominators = [], []
    for index in range(flattened.shape[0]):
        query, key, value = flattened[index].chunk(3, dim=0)
        query = query * block.temperature
        key = key.transpose(-2, -1)
        if delegated:
            weighted, weights = block.window_attention(query.contiguous(), key.contiguous(), value.contiguous())
        else:
            weighted, weights = _window_attention(query, key, value, bias)
        numerators.append(weighted)
        denominators.append(weights)
    numerator = torch.stack(numerators).unflatten(0, (batch, -1))
    denominator = torch.stack(denominators).unflatten(0, (batch, -1))
    summed = reverse(numerator, height, width, batch, size, overlap, padding)
    summed = summed.reshape(batch, block.num_heads, block.head_dim, height, width)
    counts = reverse(denominator, height, width, batch, size, overlap, padding)
    attended = (summed / counts.unsqueeze(2)).reshape(batch, channels, height, width)
    return _attention_residual(block, x, attended)


def rank_four_attention_forward(block, x):
    """Keep fixed-tile window extraction and overlap normalization within rank four."""
    batch, channels, height, width = x.shape
    if batch != 1 or block.padding_size:
        raise ValueError("Rank-four SPAN attention requires one tile with unpadded windows")
    projected = block.qkv(block.norm1(x))
    size = block.window_size
    stride = size - block.overlap_size
    heads = block.num_heads
    area = size * size
    numerators, denominators = [], []
    # Visit windows in the same row-major order as the reference overlap-add.
    for top in range(0, height - size + 1, stride):
        for left in range(0, width - size + 1, stride):
            window = projected[:, :, top:top + size, left:left + size]
            window = window.reshape(3 * heads, block.head_dim, area).transpose(1, 2)
            query, key, value = window.chunk(3, dim=0)
            weighted, weights = block.window_attention(
                (query * block.temperature).contiguous(),
                key.transpose(-2, -1).contiguous(),
                value.contiguous(),
            )
            padding = (left, width - left - size, top, height - top - size)
            numerators.append(F.pad(weighted.transpose(1, 2).reshape(batch, channels, size, size), padding))
            denominators.append(F.pad(weights.transpose(1, 2).reshape(batch, heads, size, size), padding))
    # A flattened spatial dimension lets the denominator broadcast over head features.
    numerator = sum(numerators[1:], numerators[0]).reshape(batch, heads, block.head_dim, height * width)
    denominator = sum(denominators[1:], denominators[0]).reshape(batch, heads, 1, height * width)
    attended = (numerator * torch.reciprocal(denominator)).reshape(batch, channels, height, width)
    return _attention_residual(block, x, attended)


def _attention_residual(block, x, attended):
    attended = block.hft_attention(block.proj_drop(block.proj_out(attended)))
    attended = x + block.drop_path(attended)
    return attended + block.drop_path(block.conv_ffn(block.norm2(attended)))
