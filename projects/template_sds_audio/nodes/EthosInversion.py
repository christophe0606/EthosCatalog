# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode

from common.nodes._base import ProjectNode


class EthosInversion(ProjectNode, BaseNode):
    """Run the int8 inversion model and publish its output as Q14 audio."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name)
        self.addEventInput()
        self.addEventOutput()
        self.params.payloadPool = None
        self.parameters()
