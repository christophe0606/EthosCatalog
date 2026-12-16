# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Preprocess(ProjectNode, BaseNode):
    """Prepare the model input and publish its square RGB565 image."""

    folder = "../nodes_impl"
    needsHardware = True
    params_c_types = {"pool": "void*"}

    def __init__(self, name, *, sds=False):
        super().__init__(name, identified=False)
        self.params.replay = int(sds)
        self.addEventInput()
        self.addEventOutput()
        self.parameters()
