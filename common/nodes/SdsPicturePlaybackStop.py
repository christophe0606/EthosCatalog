# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode, SDS_NODE_FOLDER
from ._sds import SDS_PARAMS_HEADER


class SdsPicturePlaybackStop(ProjectNode, BaseNode):
    """Park an event graph when its shared SDS picture playback ends."""

    folder = SDS_NODE_FOLDER
    needsHardware = True
    needsStreamRunState = True
    params_header = SDS_PARAMS_HEADER

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput()
        self.parameters()
