# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class Inference(ProjectNode, BaseNode):
    folder = "../nodes_impl"
    needsHardware = True
    params_c_types = {"pool": "void*"}

    def __init__(self, name):
        super().__init__(name, identified=False)
        self.addEventInput()
        self.addEventOutput()
        self.parameters()
        self.addVariableArg(f"params->{name}.pool")
