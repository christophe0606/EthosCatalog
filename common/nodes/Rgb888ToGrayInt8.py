# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode


class Rgb888ToGrayInt8(ProjectNode, BaseNode):
    """Publish a pooled grayscale image for the received RGB888 image."""

    params_c_types = {"pool": "void*"}

    def __init__(self, name):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.addVariableArg(f"params->{name}.pool")
