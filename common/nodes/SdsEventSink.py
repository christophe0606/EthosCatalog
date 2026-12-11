# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._base import ProjectNode, SDS_NODE_FOLDER


class SdsEventSink(ProjectNode, BaseNode):
    """Record each (uint32_t timeslot, BufferPtr payload) event as one SDS record."""

    folder = SDS_NODE_FOLDER
    usesSdsRecorder = True

    def __init__(self, name, params, *, identified=False, block_done=False):
        """Bind an SDS event sink and optionally signal when each block is handled."""
        super().__init__(name, identified=identified)
        self.addEventInput()
        if block_done:
            self.addEventOutput()
        self.addVariableArg(params)
