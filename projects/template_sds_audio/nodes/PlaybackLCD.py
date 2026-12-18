# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode

from common.nodes._base import ProjectNode


class PlaybackLCD(ProjectNode, BaseNode):
    """Display playback status at the graph's lifecycle boundaries."""

    folder = "../nodes_impl"
    params_c_types = {"stoppedFrame": "uint16_t*", "runningFrame": "uint16_t*"}

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput()
        self.parameters()
