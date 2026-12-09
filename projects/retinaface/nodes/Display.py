# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CStructType, GenericSink
from common.nodes._base import ProjectNode


class Display(ProjectNode, GenericSink):
    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        GenericSink.__init__(self, name)
        self.addInput("i", CStructType("RetinaFaceDetection", 20), 1)
        self.parameters()
