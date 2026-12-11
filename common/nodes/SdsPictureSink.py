# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode, SDS_NODE_FOLDER


class SdsPictureSink(ProjectNode, BaseNode):
    """Record the pixel payload of typed image events.

    `params` is the C++ expression for the application's SdsPictureSinkParams.
    With `frame_done=True`, oev0 posts kDo after each frame is handled.
    """

    folder = SDS_NODE_FOLDER
    usesSdsRecorder = True

    def __init__(self, name, params, *, identified=False, frame_done=False):
        super().__init__(name, identified=identified)
        self.addEventInput()
        if frame_done:
            self.addEventOutput()
        self.addVariableArg(params)
