# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import GenericSink

from common.nodes._base import ProjectNode


class SendToNode(ProjectNode, GenericSink):
    """Send PCM with its SDS timeslot and wait for the recorder's ACK."""

    folder = "../nodes_impl"
    needsHardware = True
    needsStreamRunState = True
    params_c_types = {"timeoutTicks": "uint32_t"}

    def __init__(self, name, pcm, samples):
        super().__init__(name, identified=True)
        self.addInput("i", pcm, samples)
        self.addEventInput()
        self.addEventOutput()
        self.params.payloadPool = None
        self.params.timeoutTicks = 0  # Startup supplies a nonzero RTOS timeout.
        self.parameters()
