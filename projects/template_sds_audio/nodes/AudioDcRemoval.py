# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericNode

from common.nodes._base import ProjectNode


class AudioDcRemoval(ProjectNode, GenericNode):
    """Subtract the fixed recording offset from one signed PCM frame."""

    folder = "../nodes_impl"
    params_c_types = {"offset": "int16_t"}

    def __init__(self, name, pcm, samples, *, offset=3277):
        super().__init__(name, identified=True)
        self.addInput("i", pcm, samples)
        self.addOutput("o", pcm, samples)
        self.params.offset = offset
        self.parameters()
