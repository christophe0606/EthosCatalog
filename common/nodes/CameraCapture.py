# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode


class CameraCapture(ProjectNode, BaseNode):
    """Publish one RGB565 image backed by the camera's DMA buffer."""

    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.parameters()
