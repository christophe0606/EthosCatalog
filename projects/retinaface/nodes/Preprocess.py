# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Preprocess(ProjectNode, BaseNode):
    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name, pool, sds=False):
        super().__init__(name, identified=False)
        self.addEventInput(2 if sds else 1)
        self.addEventOutput()
        self.parameters()
        self.addVariableArg(pool)
