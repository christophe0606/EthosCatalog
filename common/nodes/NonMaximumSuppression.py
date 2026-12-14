# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
import math
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode, sample_count

class NonMaximumSuppression(ProjectNode, BaseNode):
    """Stable score ordering and single-class IoU NMS; leaves boxes unclipped."""

    params_c_types = {"pool": "void*"}

    def __init__(self, name, max_boxes, iou_threshold):
        super().__init__(name, identified=False)
        if not math.isfinite(iou_threshold) or not 0 <= iou_threshold <= 1:
            raise ValueError("IoU threshold must be finite and in [0,1]")
        self.addEventInput()
        self.addEventOutput()
        self.params = dict(max_boxes=sample_count(max_boxes), iou_threshold=float(iou_threshold))
        if max_boxes > (2**31-1)//20:
            raise ValueError("Box capacity is too large")
        self.parameters()
        self.addVariableArg(f"params->{name}.pool")
