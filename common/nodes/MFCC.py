# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import *
from ._base import ProjectNode, sample_count

class MFCC(ProjectNode, GenericNode):
    """F32 time frame to cepstral coefficients using startup-supplied tables."""

    params_type_name = 'mfcc_config_t'
    params_header = f'{ProjectNode.folder}/MfccConfig.h'
    params_c_types = {
        'window': 'const float*',
        'filter_coefficients': 'const float*',
        'dct': 'const float*',
        'filter_positions': 'const uint32_t*',
        'filter_lengths': 'const uint32_t*',
    }

    def __init__(self, name, frame_samples, features):
        GenericNode.__init__(self, name, identified=False)
        self.addInput('i', CType(F32), sample_count(frame_samples))
        self.addOutput('o', CType(F32), sample_count(features))
        self.params = dict(frame_samples=frame_samples, fft_length=0, mel_filters=0,
                           features=features, log_floor=0.0)
        self.parameters()
