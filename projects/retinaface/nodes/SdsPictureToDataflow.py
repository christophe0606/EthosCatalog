# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CStructType, GenericSource
from common.nodes._base import ProjectNode


class SdsPictureToDataflow(ProjectNode, GenericSource):
    """Request an SDS picture event and produce a frame on the dataflow FIFO."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput(2)
        self.addEventOutput()
        self.addOutput("o", CStructType("RetinaFaceFrame", 12), 1)
        self.parameters()
