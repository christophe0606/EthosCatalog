# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from common.nodes._base import ProjectNode


class RpsInference(ProjectNode, BaseNode):
    """Classify a typed RGB888 image and emit the three ModelNova payloads."""

    folder = "../nodes_impl"
    needsSharedHardware = True

    def __init__(self, name):
        super().__init__(name, selectors=["picture"])
        self.addEventInput()
        self.addEventOutput(3)
        self.addVariableArg("params->hardware.model")
        self.addVariableArg("rpsOutputPool")
