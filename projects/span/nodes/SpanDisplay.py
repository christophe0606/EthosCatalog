# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class SpanDisplay(ProjectNode, BaseNode):
    """Present a scaled preview of the reconstructed RGB picture."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True, selectors=["picture"])
        self.addEventInput()
        self.parameters()
