# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class RpsDisplay(ProjectNode, BaseNode):
    """Present an RGB888 image with its matching classification result."""

    folder = "../nodes_impl"

    def __init__(self, name):
        super().__init__(name, identified=True, selectors=["picture"])
        self.addEventInput(2)
        self.addEventOutput()
