# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericSink
from ._base import ProjectNode, SDS_NODE_FOLDER, sample_count


class SdsSink(ProjectNode, GenericSink):
    """Record `samples` values of `the_type` as one SDS record per firing.

    `recorder` selects an endpoint from `HardwareParams.sds`. With playback,
    it uses the source's timeslot. For recording without playback, configure
    `period_ms` to match this node's block period. An explicit `params`
    expression selects the caller-supplied SdsSinkParams constructor.
    """

    folder = SDS_NODE_FOLDER
    usesSdsRecorder = True

    def __init__(self, name, the_type, samples, params=None, *, recorder=0,
                 period_ms=0, identified=False):
        super().__init__(name, identified=identified)
        self.addInput("i", the_type, sample_count(samples))
        if params is None:
            if type(recorder) is not int or recorder < 0:
                raise ValueError('Recorder index must be a non-negative integer')
            if type(period_ms) is not int or period_ms < 0:
                raise ValueError('Recorder period must be a non-negative integer in milliseconds')
            self.needsSharedHardware = True
            self.usesSdsSession = True
            self.addVariableArg("params->hardware.sds")
            self.addLiteralArg(recorder)
            self.addLiteralArg(period_ms)
        else:
            self.addVariableArg(params)
