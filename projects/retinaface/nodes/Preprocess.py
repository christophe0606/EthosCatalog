# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CStructType, GenericNode
from common.nodes._base import ProjectNode


class Preprocess(ProjectNode, GenericNode):
    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name, camera=False):
        GenericNode.__init__(self, name)
        frame_type = CStructType("RetinaFaceFrame", 12)
        self.addInput("i", CStructType("Rgb565Image", 24) if camera else frame_type, 1)
        self.addOutput("o", frame_type, 1)
        self.parameters()
