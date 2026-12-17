# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class OcriaBoxes(ProjectNode, BaseNode):
    """Stitch detector masks, requesting each tile before producing page boxes."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput()
        self.addEventOutput(2)
        self.params.workspace = None
        self.parameters()
