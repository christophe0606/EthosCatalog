# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode


class Rgb565RotateClockwise(ProjectNode, BaseNode):
    """Rotate an RGB565 image 90 degrees clockwise into a packed RGB565 image."""

    params_c_types = {"pool": "void*"}

    def __init__(self, name):
        super().__init__(name)
        self.addEventInput()
        self.addEventOutput()
        self.addVariableArg(f"params->{name}.pool")
