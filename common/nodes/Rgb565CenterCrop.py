# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode, sample_count

class Rgb565CenterCrop(ProjectNode, BaseNode):
    """RGB565 image view -> node-owned, tightly packed RGB888 center crop."""
    def __init__(self, name, width, height, pool):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.params = dict(width=sample_count(width), height=sample_count(height))
        if width * height > (2**31-1)//3:
            raise ValueError("RGB crop is too large")
        self.parameters()
        self.addVariableArg(pool)
