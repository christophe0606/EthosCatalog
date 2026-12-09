# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CStructType, GenericSource
from common.nodes._base import ProjectNode


class Capture(ProjectNode, GenericSource):
    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        GenericSource.__init__(self, name)
        self.addOutput("o", CStructType("RetinaFaceFrame", 12), 1)
        self.parameters()
