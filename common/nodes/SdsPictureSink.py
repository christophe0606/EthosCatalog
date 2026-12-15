# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode
from ._sds import SdsConfiguredNode


class SdsPictureSink(SdsConfiguredNode, BaseNode):
    """Record the pixel payload of typed image events.

    With `frame_done=True`, oev0 posts kDo after each frame is handled.
    """

    usesSdsRecorder = True

    def __init__(self, name, *, direct=False, identified=False, frame_done=False,
                 recorder=0, preserve_source_timeslot=False):
        super().__init__(name, identified=identified)
        self.addEventInput()
        if frame_done:
            self.addEventOutput()
        settings = {
            "pictureBytes": ("uint32_t", 0),
            "recording": ("SdsPictureRecordTiming", {
                "timeoutTicks": 0,
                "preserveSourceTimeslot": int(preserve_source_timeslot),
            }),
            "format": ("uint32_t", 0),
        }
        if not direct:
            settings["recorderIndex"] = ("size_t", recorder)
        self.configure(settings, pointers={"stream": "void*"} if direct else None, direct=direct)
        self.parameters()
