# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericSink
from ._base import sample_count
from ._sds import SdsConfiguredNode


class SdsSink(SdsConfiguredNode, GenericSink):
    """Record `samples` values of `the_type` as one SDS record per firing.

    `recorder` selects an endpoint from `hw_->sds`. With playback,
    it uses the source's timeslot. For recording without playback, configure
    `period_ms` to match this node's block period.
    """

    usesSdsRecorder = True

    def __init__(self, name, the_type, samples, *, direct=False, recorder=0,
                 period_ms=0, identified=False):
        super().__init__(name, identified=identified)
        self.addInput("i", the_type, sample_count(samples))
        self.needsStreamRunState = not direct
        if direct:
            self.configure({}, pointers={"stream": "void*", "timing": "const struct SdsPlaybackTiming*"}, direct=True)
        else:
            if type(recorder) is not int or recorder < 0:
                raise ValueError('Recorder index must be a non-negative integer')
            if type(period_ms) is not int or period_ms < 0:
                raise ValueError('Recorder period must be a non-negative integer in milliseconds')
            self.configure({"recorderIndex": ("size_t", recorder), "periodMs": ("uint32_t", period_ms)})
        self.parameters()
