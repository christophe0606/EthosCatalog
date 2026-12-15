# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericSource
from ._base import sample_count
from ._sds import SdsConfiguredNode


class SdsSource(SdsConfiguredNode, GenericSource):
    """Play one SDS record per firing as `samples` values of `the_type`.

    The shared form takes the sample rate and frames per record and uses
    `hw_->sds`. Direct handles and timing are initialized through AppParams.
    Use `max_gap_ms` instead of a sample rate for timestamp-paced records.
    """

    usesSdsPlayback = True

    def __init__(self, name, the_type, samples, *, direct=False, sample_rate=None,
                 frames_per_record=None, max_gap_ms=None, identified=False):
        super().__init__(name, identified=identified)
        self.addOutput("o", the_type, sample_count(samples))
        self.needsStreamRunState = not direct
        if max_gap_ms is not None:
            if direct or sample_rate is not None or frames_per_record is not None:
                raise ValueError("Timestamp pacing requires a session and no fixed sample rate")
            self.configure({
                "maxGapMs": ("uint32_t", sample_count(max_gap_ms)),
                "readTimeoutMs": ("uint32_t", 2000),
                "writeTimeoutMs": ("uint32_t", 500),
            })
            self.params_type_name = "SdsSourceRecordedSettings"
        else:
            settings = {
                "sampleRate": ("uint32_t", sample_count(sample_rate)),
                "framesPerRecord": ("uint32_t", sample_count(frames_per_record)),
            }
            if direct:
                self.configure(settings, pointers={"stream": "void*", "timing": "struct SdsPlaybackTiming*"}, direct=True)
            else:
                self.configure(settings)
        self.parameters()
