# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class OcriaDisplay(ProjectNode, BaseNode):
    """Present and publish the annotated image, then release its text."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput(2)
        self.addEventOutput(2)
        self.parameters()
