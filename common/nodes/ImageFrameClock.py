# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode


class ImageFrameClock(ProjectNode, BaseNode):
    """Request a frame at graph resume and after each completed presentation."""

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput()
        self.addEventOutput()
