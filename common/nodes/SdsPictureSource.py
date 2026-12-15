# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._sds import SdsConfiguredNode


class SdsPictureSource(SdsConfiguredNode, BaseNode):
    """Read one SDS picture on kDo and emit a typed image or legacy picture event.

    The second output emits pictureEnd, pictureError, and pictureDropped.
    By default the source uses the playback slot from the SDS session.
    """

    usesSdsPlayback = True

    def __init__(self, name, *, direct=False, identified=False, max_gap_ms=0):
        super().__init__(name, identified=identified,
                         selectors=["picture", "pictureEnd", "pictureError", "pictureDropped"])
        self.addEventInput()
        self.addEventOutput(2)
        settings = {
            "pictureBytes": ("uint32_t", 0),
            "playback": ("SdsPictureReplayTiming", {
                "timeoutTicks": 0,
                "framesPerSecond": 0,
                "maxGapMs": max_gap_ms,
            }),
            "overflowPolicy": ("uint32_t", 0),
            "statusHandlesErrors": ("uint32_t", 0),
            "format": ("uint32_t", 0),
            "width": ("uint32_t", 0),
            "height": ("uint32_t", 0),
        }
        pointers = {"pool": "void*"}
        if direct:
            pointers.update(stream="void*", streamHandle="void* const*")
        self.configure(settings, pointers=pointers, direct=direct)
        self.needsStreamRunState = not direct
        self.parameters()
