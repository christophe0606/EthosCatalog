# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode


class SdsPictureSink(ProjectNode, BaseNode):
    """Record opaque payloads or typed images as SDS records.

    `params` is the C++ expression for the application's SdsPictureSinkParams.
    With `frame_done=True`, oev0 posts kDo after each frame is handled.
    """

    usesSdsRecorder = True

    def __init__(self, name, params, *, identified=False, frame_done=False):
        super().__init__(name, identified=identified, selectors=["picture"])
        self.addEventInput()
        if frame_done:
            self.addEventOutput()
        self.addVariableArg(params)
