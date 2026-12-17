# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class OcriaLines(ProjectNode, BaseNode):
    """Alternate crop staging and CTC decoding until the page is ready."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput(2)
        self.addEventOutput(2)
        self.params.textPool = None
        self.parameters()
