# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericSource
from ._base import ProjectNode, sample_count


class SdsSource(ProjectNode, GenericSource):
    """Play one SDS record per firing as `samples` values of `the_type`.

    The shared form takes the sample rate and frames per record and uses
    `HardwareParams.sds`. An explicit `params` expression selects the
    caller-supplied SdsSourceParams constructor.
    """

    usesSdsPlayback = True

    def __init__(self, name, the_type, samples, params=None, *, sample_rate=None,
                 frames_per_record=None, identified=False):
        super().__init__(name, identified=identified)
        self.addOutput("o", the_type, sample_count(samples))
        if params is None:
            self.needsSharedHardware = True
            self.usesSdsSession = True
            self.addVariableArg("params->hardware.sds")
            self.addLiteralArg(sample_count(sample_rate))
            self.addLiteralArg(sample_count(frames_per_record))
        else:
            self.addVariableArg(params)
