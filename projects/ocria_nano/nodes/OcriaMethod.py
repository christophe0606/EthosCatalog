# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class OcriaMethod(ProjectNode, BaseNode):
    """Execute one cached method and stage its validated float output."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name, *, method):
        if type(method) is not int or method not in (0, 1):
            raise ValueError("OCRia method must be 0 (detect) or 1 (recognize)")
        super().__init__(name)
        self.addEventInput()
        self.addEventOutput()
        self.params.method = method
        self.parameters()
