# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the SDS speech demo or, with --micro, the microphone graph."""
import argparse
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from cmsis_stream.cg.scheduler import CType, Graph, SINT16
from common.nodes import SdsSource
from common.stream_graph import DRIVER_COLOR, GraphStyle, mk_app
from projects.zipformer_small.nodes import (Capture, FeatureSender, StatelessPredictor, StreamingEncoder,
                                            TransducerDecoder, TransducerJoiner, TranscriptLCD)

SAMPLES = 160


def make_graph(microphone):
    graph = Graph()
    source = (Capture('microphone', SAMPLES) if microphone else
              SdsSource('sds_source', CType(SINT16), SAMPLES, sample_rate=16000,
                        frames_per_record=SAMPLES))
    features = FeatureSender('log_mel', SAMPLES)
    encoder = StreamingEncoder('encoder')
    decoder = TransducerDecoder('greedy_decode')
    predictor = StatelessPredictor('predictor')
    joiner = TransducerJoiner('joiner')
    lcd = TranscriptLCD('lcd')
    graph.connect(source.o, features.i)
    graph.connect(features['oev0'], encoder['iev0'])
    graph.connect(encoder['oev0'], decoder['iev0'])
    graph.connect(decoder['oev0'], lcd['iev0'])
    graph.connect(decoder['oev1'], features['iev0'])
    graph.connect(decoder['oev2'], predictor['iev0'])
    graph.connect(decoder['oev2'], joiner['iev0'])
    graph.connect(features['oev1'], lcd['iev1'])
    return graph


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--micro', action='store_true', help='generate the live microphone graph')
    parser.add_argument('--graph-only', action='store_true', help='draw the graph without generating C++')
    args = parser.parse_args()
    mk_app(
        make_graph(args.micro), Path(__file__).resolve().parent / ('generated_mic' if args.micro else 'generated'),
        globals=dict(MIC_BLOCK_SAMPLES=SAMPLES),
        runtime=dict(
            CMSISSTREAM_EVENT_QUEUE_LENGTH=8,
            CMSISSTREAM_EVT_THREAD_STACK_SIZE=16384,
            CMSISSTREAM_STREAM_THREAD_STACK_SIZE=8192,
            CMSISSTREAM_STREAM_THREAD_PRIORITY='osPriorityRealtime',
            CMSISSTREAM_EVT_NORMAL_PRIORITY='osPriorityHigh',
            CMSISSTREAM_NB_MAX_EVENTS=12,
            CMSISSTREAM_NB_MAX_BUFS=4,
        ),
        source_notice='// Copyright 2026 Arm Limited and/or its affiliates.\n// SPDX-License-Identifier: Apache-2.0\n',
        style=GraphStyle({'microphone': DRIVER_COLOR, 'sds_source': DRIVER_COLOR,
                          'encoder': '#00796B', 'predictor': '#00796B',
                          'joiner': '#00796B', 'lcd': DRIVER_COLOR}),
        graph_only=args.graph_only, run_control=True,
    )
