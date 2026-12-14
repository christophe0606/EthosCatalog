# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CType, GenericSource, SINT16
from ._base import sample_count
from ._sds import SdsConfiguredNode


class SDSMicrophone(SdsConfiguredNode, GenericSource):
    """Publish a block of mono PCM from SDS Playback or live microphone Record."""

    usesSdsPlayback = True
    needsStreamRunState = True

    def __init__(self, name, samples, *, sample_rate, max_gap_ms=250):
        super().__init__(name, identified=True)
        self.addOutput("o", CType(SINT16), sample_count(samples))
        self.configure({
            "sampleRate": ("uint32_t", sample_count(sample_rate)),
            "maxGapMs": ("uint32_t", sample_count(max_gap_ms)),
            "readTimeoutMs": ("uint32_t", 2000),
            "writeTimeoutMs": ("uint32_t", 500),
        })
        self.parameters()
