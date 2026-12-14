# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._sds import SdsConfiguredNode


class SdsEventSink(SdsConfiguredNode, BaseNode):
    """Record each (uint32_t timeslot, BufferPtr payload) event as one SDS record."""

    usesSdsRecorder = True

    def __init__(self, name, *, direct=False, identified=False, block_done=False, recorder=0):
        """Bind an SDS event sink and optionally signal when each block is handled."""
        super().__init__(name, identified=identified)
        self.addEventInput()
        if block_done:
            self.addEventOutput()
        settings = {"recordBytes": ("uint32_t", 0), "timeoutTicks": ("uint32_t", 0)}
        if not direct:
            settings["recorderIndex"] = ("size_t", recorder)
        self.configure(settings, pointers={"stream": "void*"} if direct else None, direct=direct)
        self.parameters()
