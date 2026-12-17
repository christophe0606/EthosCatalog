# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from common.nodes.SdsEventSink import SdsEventSink


class OcriaRecord(SdsEventSink):
    """Record each timestamped text payload and acknowledge it to the clock."""

    folder = "../nodes_impl"
    needsHardware = True

    def __init__(self, name):
        super().__init__(name, block_done=True, recorder=0)
        self.params_type_name = "SdsEventSinkSettings"
