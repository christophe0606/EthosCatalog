# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Preprocess(ProjectNode, BaseNode):
    folder = "../nodes_impl"
    needsHardware = True
    params_c_types = {"pool": "void*"}

    def __init__(self, name, *, sds=False):
        super().__init__(name, identified=False)
        self.needsStreamRunState = sds
        self.addEventInput(2 if sds else 1)
        self.addEventOutput()
        self.parameters()
