# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CStructType, GenericNode
from common.nodes._base import ProjectNode


class Decode(ProjectNode, GenericNode):
    folder = "../nodes_impl"

    def __init__(self, name):
        GenericNode.__init__(self, name)
        self.addInput("i", CStructType("RetinaFacePrediction", 16), 1)
        self.addOutput("o", CStructType("RetinaFaceDetection", 20), 1)
