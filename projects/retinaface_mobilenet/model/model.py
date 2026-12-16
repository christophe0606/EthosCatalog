# SPDX-License-Identifier: MIT
# Copyright (c) 2019
# Adapted from biubug6/Pytorch_Retinaface for a fixed-shape detection export.
"""RetinaFace MobileNetV1 0.25× with checkpoint-compatible module names."""

import hashlib

import torch
from torch import nn
from torch.nn import functional as F

INPUT_SHAPE = (1, 320, 320, 3)
BGR_MEANS = (104, 117, 123)
STRIDES = (8, 16, 32)
PRIOR_SIZES = ((16, 32), (64, 128), (256, 512))
CHECKPOINT_SHA256 = "2979b33ffafda5d74b6948cd7a5b9a7a62f62b949cef24e95fd15d2883a65220"


def _conv(channels_in, channels_out, kernel=3, stride=1, groups=1, *, activate=True):
    layers = [
        nn.Conv2d(channels_in, channels_out, kernel, stride, kernel // 2, groups=groups, bias=False),
        nn.BatchNorm2d(channels_out),
    ]
    if activate:
        layers.append(nn.LeakyReLU(0.1))
    return nn.Sequential(*layers)


def _depthwise(channels_in, channels_out, stride=1):
    return nn.Sequential(
        *_conv(channels_in, channels_in, stride=stride, groups=channels_in),
        *_conv(channels_in, channels_out, kernel=1),
    )


class MobileNetV1(nn.Module):
    """Return the three backbone stages used by the feature pyramid."""

    def __init__(self):
        super().__init__()
        self.stage1 = nn.Sequential(
            _conv(3, 8, stride=2),
            _depthwise(8, 16),
            _depthwise(16, 32, stride=2),
            _depthwise(32, 32),
            _depthwise(32, 64, stride=2),
            _depthwise(64, 64),
        )
        self.stage2 = nn.Sequential(
            _depthwise(64, 128, stride=2),
            *(_depthwise(128, 128) for _ in range(5)),
        )
        self.stage3 = nn.Sequential(_depthwise(128, 256, stride=2), _depthwise(256, 256))

    def forward(self, image):
        stride8 = self.stage1(image)
        stride16 = self.stage2(stride8)
        return stride8, stride16, self.stage3(stride16)


class FeaturePyramid(nn.Module):
    """Project to 64 channels and merge adjacent levels top down."""

    def __init__(self):
        super().__init__()
        self.output1 = _conv(64, 64, kernel=1)
        self.output2 = _conv(128, 64, kernel=1)
        self.output3 = _conv(256, 64, kernel=1)
        self.merge1 = _conv(64, 64)
        self.merge2 = _conv(64, 64)

    def forward(self, features):
        stride32 = self.output3(features[2])
        stride16 = self.merge2(
            self.output2(features[1]) + F.interpolate(stride32, scale_factor=2, mode="nearest")
        )
        stride8 = self.merge1(
            self.output1(features[0]) + F.interpolate(stride16, scale_factor=2, mode="nearest")
        )
        return stride8, stride16, stride32


class SSH(nn.Module):
    """Combine three receptive fields into a 64-channel detection feature."""

    def __init__(self):
        super().__init__()
        self.conv3X3 = _conv(64, 32, activate=False)
        self.conv5X5_1 = _conv(64, 16)
        self.conv5X5_2 = _conv(16, 16, activate=False)
        self.conv7X7_2 = _conv(16, 16)
        self.conv7x7_3 = _conv(16, 16, activate=False)

    def forward(self, features):
        shared = self.conv5X5_1(features)
        branches = (
            self.conv3X3(features),
            self.conv5X5_2(shared),
            self.conv7x7_3(self.conv7X7_2(shared)),
        )
        return F.relu(torch.cat(branches, dim=1))


class Head(nn.Module):
    """Predict two anchors per spatial location and preserve their order."""

    def __init__(self, values_per_anchor):
        super().__init__()
        self.conv1x1 = nn.Conv2d(64, 2 * values_per_anchor, 1)

    def forward(self, features):
        return self.conv1x1(features).permute(0, 2, 3, 1)


class RetinaFace(nn.Module):
    """Accept NHWC centered BGR and emit alternating logits/box maps at strides 8/16/32."""

    def __init__(self, landmarks=False):
        super().__init__()
        self.landmarks = landmarks
        self.body = MobileNetV1()
        self.fpn = FeaturePyramid()
        self.ssh1 = SSH()
        self.ssh2 = SSH()
        self.ssh3 = SSH()
        self.ClassHead = nn.ModuleList(Head(2) for _ in STRIDES)
        self.BboxHead = nn.ModuleList(Head(4) for _ in STRIDES)
        self.LandmarkHead = nn.ModuleList(Head(10) for _ in STRIDES)

    def forward(self, image):
        pyramid = self.fpn(self.body(image.permute(0, 3, 1, 2)))
        outputs = []
        for level, context in enumerate((self.ssh1, self.ssh2, self.ssh3)):
            features = context(pyramid[level])
            outputs.extend((self.ClassHead[level](features), self.BboxHead[level](features)))
            if self.landmarks:
                outputs.append(self.LandmarkHead[level](features))
        return tuple(outputs)


def load_checkpoint(path, *, landmarks=False):
    """Verify the detector checkpoint before loading its tensors."""
    with path.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != CHECKPOINT_SHA256:
            raise ValueError(f"Unexpected RetinaFace MobileNet checkpoint checksum: {path}")
    state = torch.load(path, map_location="cpu", weights_only=True)
    model = RetinaFace(landmarks)
    model.load_state_dict(state, strict=True)
    return model.eval()


def fold_batch_norm(model):
    """Fold adjacent convolution and inference batch normalization for PTQ."""
    for module in model.modules():
        if not isinstance(module, nn.Sequential):
            continue
        for index, operation in enumerate(module):
            if isinstance(operation, nn.BatchNorm2d):
                module[index - 1] = torch.nn.utils.fusion.fuse_conv_bn_eval(module[index - 1], operation)
                module[index] = nn.Identity()
    return model
