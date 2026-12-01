# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class SpanTiles(ProjectNode, BaseNode):
    """Convert raw RGB to one model tile at a time by reflecting image edges."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True,
                         selectors=["picture", "pictureEnd", "pictureError", "pictureDropped",
                                    "nextTile", "tile"])
        self.addEventInput(3)
        self.addEventOutput()
        self.parameters()
