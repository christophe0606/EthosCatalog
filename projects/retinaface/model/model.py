# SPDX-License-Identifier: MIT
# Copyright (c) 2019 Sefik Ilkin Serengil
# Adapted for fixed 320 x 320 export from serengil/retinaface 1984ad33047f1457df7e8db1ed9013cc5690449d.
from pathlib import Path

import torch
from torch import nn
import torch.nn.functional as F


# pylint: disable=too-many-instance-attributes, too-few-public-methods

# every batch normalization layer of the original model uses this epsilon
BN_EPS = 1.9999999494757503e-05

INPUT_SHAPE = (1, 320, 320, 3)
STRIDES = (32, 16, 8)


def _bn(channels: int) -> nn.BatchNorm2d:
    return nn.BatchNorm2d(channels, eps=BN_EPS)


def _conv(in_channels: int, out_channels: int, kernel_size: int, stride: int = 1, bias=True):
    # tensorflow model applies explicit zero padding before valid convolutions
    return nn.Conv2d(
        in_channels,
        out_channels,
        kernel_size=kernel_size,
        stride=stride,
        padding=kernel_size // 2,
        bias=bias,
    )


class ResidualUnit(nn.Module):
    """
    Pre-activation bottleneck unit of ResNet50 v2.
    Module names follow tensorflow layer names (e.g. stage1_unit1_bn1 -> stage1.unit1.bn1)
    """

    def __init__(self, in_channels: int, mid_channels: int, stride: int, shortcut: bool):
        super().__init__()
        out_channels = mid_channels * 4
        self.bn1 = _bn(in_channels)
        self.conv1 = _conv(in_channels, mid_channels, 1, bias=False)
        self.bn2 = _bn(mid_channels)
        self.conv2 = _conv(mid_channels, mid_channels, 3, stride=stride, bias=False)
        self.bn3 = _bn(mid_channels)
        self.conv3 = _conv(mid_channels, out_channels, 1, bias=False)
        self.sc = (
            _conv(in_channels, out_channels, 1, stride=stride, bias=False) if shortcut else None
        )

    def forward(self, x: torch.Tensor):
        """
        Returns unit output and its relu2 activation, which feeds the ssh lateral connections
        """
        relu1 = F.relu(self.bn1(x))
        relu2 = F.relu(self.bn2(self.conv1(relu1)))
        relu3 = F.relu(self.bn3(self.conv2(relu2)))
        out = self.conv3(relu3)
        shortcut = self.sc(relu1) if self.sc is not None else x
        return out + shortcut, relu2


class ContextModule(nn.Module):
    """
    SSH detection module. Module names follow tensorflow layer names
    (e.g. ssh_m1_det_context_conv3_1 -> ssh_m1_det.context_conv3_1)
    """

    def __init__(self, channels: int = 256):
        super().__init__()
        half = channels // 2
        self.conv1 = _conv(channels, channels, 3)
        self.conv1_bn = _bn(channels)
        self.context_conv1 = _conv(channels, half, 3)
        self.context_conv1_bn = _bn(half)
        self.context_conv2 = _conv(half, half, 3)
        self.context_conv2_bn = _bn(half)
        self.context_conv3_1 = _conv(half, half, 3)
        self.context_conv3_1_bn = _bn(half)
        self.context_conv3_2 = _conv(half, half, 3)
        self.context_conv3_2_bn = _bn(half)

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        conv1 = self.conv1_bn(self.conv1(x))
        context1 = F.relu(self.context_conv1_bn(self.context_conv1(x)))
        context2 = self.context_conv2_bn(self.context_conv2(context1))
        context3 = F.relu(self.context_conv3_1_bn(self.context_conv3_1(context1)))
        context3 = self.context_conv3_2_bn(self.context_conv3_2(context3))
        return F.relu(torch.cat([conv1, context2, context3], dim=1))


class Head(nn.Module):
    """
    Classification, bounding box and landmark heads for a single stride
    """

    def __init__(self, channels: int = 512, num_anchors: int = 2):
        super().__init__()
        self.cls_score = nn.Conv2d(channels, num_anchors * 2, kernel_size=1)
        self.bbox_pred = nn.Conv2d(channels, num_anchors * 4, kernel_size=1)
        self.landmark_pred = nn.Conv2d(channels, num_anchors * 10, kernel_size=1)

    def forward(self, x: torch.Tensor, landmarks: bool):
        outputs = (self.cls_score(x), self.bbox_pred(x))
        return (*outputs, self.landmark_pred(x)) if landmarks else outputs


class RetinaFace(nn.Module):
    """RetinaFace ResNet50 at 320?320 with RGB input in NHWC and [0,255].

    Return NHWC logits, box deltas and optional landmark deltas at strides
    32, 16 and 8. At this shape each pyramid upsample already matches its skip.
    """

    def __init__(self, landmarks=False):
        super().__init__()
        self.landmarks = landmarks
        self.bn_data = _bn(3)
        self.conv0 = _conv(3, 64, 7, stride=2, bias=False)
        self.bn0 = _bn(64)

        in_channels = 64
        for stage_idx, (mid_channels, units) in enumerate(
            [(64, 3), (128, 4), (256, 6), (512, 3)], start=1
        ):
            stage = nn.ModuleDict()
            for unit_idx in range(1, units + 1):
                first = unit_idx == 1
                stage[f"unit{unit_idx}"] = ResidualUnit(
                    in_channels=in_channels,
                    mid_channels=mid_channels,
                    stride=2 if first and stage_idx > 1 else 1,
                    shortcut=first,
                )
                in_channels = mid_channels * 4
            setattr(self, f"stage{stage_idx}", stage)

        self.bn1 = _bn(2048)

        # feature pyramid
        self.ssh_c3_lateral = _conv(2048, 256, 1)
        self.ssh_c3_lateral_bn = _bn(256)
        self.ssh_c2_lateral = _conv(512, 256, 1)
        self.ssh_c2_lateral_bn = _bn(256)
        self.ssh_c2_aggr = _conv(256, 256, 3)
        self.ssh_c2_aggr_bn = _bn(256)
        self.ssh_m1_red_conv = _conv(256, 256, 1)
        self.ssh_m1_red_conv_bn = _bn(256)
        self.ssh_c1_aggr = _conv(256, 256, 3)
        self.ssh_c1_aggr_bn = _bn(256)

        # ssh context modules
        self.ssh_m3_det = ContextModule()
        self.ssh_m2_det = ContextModule()
        self.ssh_m1_det = ContextModule()

        # heads
        self.face_rpn_stride32 = Head()
        self.face_rpn_stride16 = Head()
        self.face_rpn_stride8 = Head()

    @staticmethod
    def _run_stage(stage: nn.ModuleDict, x: torch.Tensor):
        first_relu2 = None
        for unit in stage.values():
            x, relu2 = unit(x)
            if first_relu2 is None:
                first_relu2 = relu2
        return x, first_relu2

    def forward(self, x: torch.Tensor) -> tuple[torch.Tensor, ...]:
        x = x.permute(0, 3, 1, 2)  # NHWC -> NCHW

        x = self.bn_data(x)
        x = F.relu(self.bn0(self.conv0(x)))
        # zero padding is used in the original model. it is safe because inputs are non-negative
        x = F.max_pool2d(x, kernel_size=3, stride=2, padding=1)

        x, _ = self._run_stage(self.stage1, x)
        x, _ = self._run_stage(self.stage2, x)
        x, stage3_unit1_relu2 = self._run_stage(self.stage3, x)
        x, stage4_unit1_relu2 = self._run_stage(self.stage4, x)
        x = F.relu(self.bn1(x))

        c3 = F.relu(self.ssh_c3_lateral_bn(self.ssh_c3_lateral(x)))
        c2 = F.relu(self.ssh_c2_lateral_bn(self.ssh_c2_lateral(stage4_unit1_relu2)))
        c1 = F.relu(self.ssh_m1_red_conv_bn(self.ssh_m1_red_conv(stage3_unit1_relu2)))

        c3_up = F.interpolate(c3, scale_factor=2, mode="nearest")
        c2 = F.relu(self.ssh_c2_aggr_bn(self.ssh_c2_aggr(c2 + c3_up)))

        c2_up = F.interpolate(c2, scale_factor=2, mode="nearest")
        c1 = F.relu(self.ssh_c1_aggr_bn(self.ssh_c1_aggr(c1 + c2_up)))

        outputs = []
        for features, context, head in [
            (c3, self.ssh_m3_det, self.face_rpn_stride32),
            (c2, self.ssh_m2_det, self.face_rpn_stride16),
            (c1, self.ssh_m1_det, self.face_rpn_stride8),
        ]:
            outputs.extend(head(context(features), self.landmarks))

        # NCHW -> NHWC to be compatible with tensorflow model's outputs
        return tuple(output.permute(0, 2, 3, 1) for output in outputs)



def load_checkpoint(path: Path, *, landmarks=False):
    """Import every weight of the published Serengil checkpoint."""
    model = RetinaFace(landmarks).eval()
    if path.suffix == ".pth":
        model.load_state_dict(torch.load(path, map_location="cpu", weights_only=True))
    elif path.suffix == ".h5":
        _import_hdf5(model, path)
    else:
        raise ValueError("Expected the upstream retinaface.h5 or retinaface.pth")
    return model


def _import_hdf5(model, path):
    import h5py
    import re

    with h5py.File(path) as checkpoint, torch.no_grad():
        for name, layer in model.named_modules():
            if not isinstance(layer, (nn.BatchNorm2d, nn.Conv2d)):
                continue
            head = re.fullmatch(r"face_rpn_stride(32|16|8)\.(.+)", name)
            keras_name = f"face_rpn_{head[2]}_stride{head[1]}" if head else name.replace(".", "_")
            weights = checkpoint[keras_name]
            tensors = {key.split("/")[-1].split(":")[0]: torch.from_numpy(weights[key][...])
                       for key in weights.attrs["weight_names"].astype(str)}
            if isinstance(layer, nn.Conv2d):
                layer.weight.copy_(tensors["kernel"].permute(3, 2, 0, 1))
                if layer.bias is not None:
                    layer.bias.copy_(tensors["bias"])
            else:
                layer.weight.copy_(tensors["gamma"])
                layer.bias.copy_(tensors["beta"])
                layer.running_mean.copy_(tensors["moving_mean"])
                layer.running_var.copy_(tensors["moving_variance"])


def fold_batch_norm(model):
    """Fold conv/BN pairs and use a channelwise affine convolution for remaining BNs."""
    from torch.nn.utils.fusion import fuse_conv_bn_eval

    for module in model.modules():
        for name, norm in list(module.named_children()):
            if not isinstance(norm, nn.BatchNorm2d):
                continue
            preceding = {"bn0": "conv0", "bn2": "conv1", "bn3": "conv2"}.get(name)
            if name.endswith("_bn"):
                preceding = name.removesuffix("_bn")
            if preceding:
                fused = fuse_conv_bn_eval(getattr(module, preceding), norm)
                setattr(module, preceding, fused)
                setattr(module, name, nn.Identity())
                continue
            channels = norm.num_features
            affine = nn.Conv2d(channels, channels, 1, groups=channels)
            with torch.no_grad():
                scale = norm.weight * torch.rsqrt(norm.running_var + norm.eps)
                affine.weight.copy_(scale.reshape(-1, 1, 1, 1))
                affine.bias.copy_(norm.bias - norm.running_mean * scale)
            setattr(module, name, affine.eval())
    return model
