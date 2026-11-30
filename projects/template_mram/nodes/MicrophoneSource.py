# SPDX-License-Identifier: Apache-2.0
from common.nodes import MicrophoneSource as PCMSource


class MicrophoneSource(PCMSource):
    """Capture one block of mono SINT16 PCM from the DevKit-E8 microphone."""

    folder = "../nodes_impl"
    needsHardware = False

    def __init__(self, name, samples, sample_rate):
        self.params = {"sample_rate": sample_rate}
        super().__init__(name, samples)
