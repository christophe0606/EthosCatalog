# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericSource
from ._base import ProjectNode, SDS_NODE_FOLDER, sample_count


class SdsSource(ProjectNode, GenericSource):
    """Play one SDS record per firing as `samples` values of `the_type`.

    The shared form takes the sample rate and frames per record and uses
    `HardwareParams.sds`. An explicit `params` expression selects the
    caller-supplied SdsSourceParams constructor.
    Use `max_gap_ms` instead of a sample rate for timestamp-paced records.
    """

    folder = SDS_NODE_FOLDER
    usesSdsPlayback = True

    def __init__(self, name, the_type, samples, params=None, *, sample_rate=None,
                 frames_per_record=None, max_gap_ms=None, identified=False):
        super().__init__(name, identified=identified)
        self.addOutput("o", the_type, sample_count(samples))
        if params is None:
            self.needsSharedHardware = True
            self.usesSdsSession = True
            self.addVariableArg("params->hardware.sds")
            if max_gap_ms is None:
                self.addLiteralArg(sample_count(sample_rate))
                self.addLiteralArg(sample_count(frames_per_record))
            else:
                if sample_rate is not None or frames_per_record is not None:
                    raise ValueError("Use a sample rate or timestamp pacing")
                self.addVariableArg(f"SdsRecordedPlayback{{{sample_count(max_gap_ms)}}}")
        else:
            if max_gap_ms is not None:
                raise ValueError("Timestamp pacing requires a shared SDS session")
            self.addVariableArg(params)
