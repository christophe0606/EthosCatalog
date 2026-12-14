# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode, sample_count

class Rgb565CenterCrop(ProjectNode, BaseNode):
    """Publish a packed RGB888 center crop, optionally resized to width and height."""


    params_c_types = {"pool": "void*"}

    def __init__(self, name, width, height, *, resize=False):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.params = dict(width=sample_count(width), height=sample_count(height), resize=int(resize))
        if width * height > (2**31-1)//3:
            raise ValueError("RGB crop is too large")
        self.parameters()
        self.addVariableArg(f"params->{name}.pool")
        self.addVariableArg(f"params->{name}.resize != 0")
