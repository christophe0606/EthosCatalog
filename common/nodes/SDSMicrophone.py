# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import CType, GenericSource, SINT16
from ._base import ProjectNode, SDS_NODE_FOLDER, sample_count


class SDSMicrophone(ProjectNode, GenericSource):
    """Publish a block of mono PCM from SDS Playback or live microphone Record."""

    folder = SDS_NODE_FOLDER
    usesSdsPlayback = True
    usesSdsSession = True

    def __init__(self, name, samples, params):
        """Bind an application-owned SDSMicrophoneParams expression."""
        super().__init__(name, identified=True)
        self.addOutput("o", CType(SINT16), sample_count(samples))
        self.addVariableArg(params)
