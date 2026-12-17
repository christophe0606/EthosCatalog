# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class OcriaPack(ProjectNode, BaseNode):
    """Stage the first or next detector input for a leased RGB565 page."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name)
        self.addEventInput(2)
        self.addEventOutput()
        self.parameters()
