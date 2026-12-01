# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class SpanStitch(ProjectNode, BaseNode):
    """Blend overlapping tiles into a byte RGB picture using a rolling strip."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True, selectors=["tileResult", "picture", "nextTile"])
        self.addEventInput()
        self.addEventOutput(2)
        self.parameters()
