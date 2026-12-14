# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import *
from ._base import ProjectNode, sample_count
class LogMel(ProjectNode, GenericNode):
    """Windowed F32 frame to log-mel magnitudes using startup-supplied tables."""

    params_type_name = 'log_mel_config_t'
    params_header = f'{ProjectNode.folder}/LogMelConfig.h'
    params_c_types = {'window': 'const float*', 'weights': 'const float*'}

    def __init__(self, name, frame_samples, bands):
        GenericNode.__init__(self, name, identified=False)
        self.addInput('i', CType(F32), sample_count(frame_samples))
        self.addOutput('o', CType(F32), sample_count(bands))
        self.params = dict(frame_samples=frame_samples, fft_length=0, bands=bands, offset=0.0)
        self.parameters()
