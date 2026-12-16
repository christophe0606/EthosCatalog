# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Display(ProjectNode, BaseNode):
    """Present the image and its boxes, then request the next frame."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.params.previewEdge = 320
        self.addEventInput(2)
        self.addEventOutput()
        self.parameters()
