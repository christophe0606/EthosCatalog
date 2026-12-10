# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode


class SdsPictureSink(ProjectNode, BaseNode):
    """Record legacy picture events or typed image events as SDS records.

    `params` is the C++ expression for the application's SdsPictureSinkParams.
    """

    usesSdsRecorder = True

    def __init__(self, name, params, *, identified=False):
        super().__init__(name, identified=identified, selectors=["picture"])
        self.addEventInput()
        self.addVariableArg(params)
