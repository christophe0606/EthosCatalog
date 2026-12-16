# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Postprocess(ProjectNode, BaseNode):
    """Decode the network heads and publish the retained face boxes."""

    folder = "../nodes_impl"
    params_c_types = {"pool": "void*"}

    def __init__(self, name):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.parameters()
