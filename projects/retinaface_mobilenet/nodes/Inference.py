# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Inference(ProjectNode, BaseNode):
    """Run the RetinaFace forward method and publish its three heads."""

    folder = "../nodes_impl"
    needsHardware = True
    params_c_types = {"headPool": "void*"}

    def __init__(self, name):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.parameters()
