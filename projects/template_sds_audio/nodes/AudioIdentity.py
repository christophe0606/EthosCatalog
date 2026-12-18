# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode

from common.nodes._base import ProjectNode


class AudioIdentity(ProjectNode, BaseNode):
    """Fan out each validated Q14 audio event with its original timeslot."""

    folder = "../nodes_impl"
    params_c_types = {"recordBytes": "uint32_t"}

    def __init__(self, name):
        super().__init__(name, identified=True)
        self.addEventInput()
        self.addEventOutput()
        self.params.recordBytes = 160
        self.parameters()
