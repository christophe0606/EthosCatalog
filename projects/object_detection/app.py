# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate CMSIS Stream capture, grayscale, inference, decode and LCD graph."""
from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from cmsis_stream.cg.scheduler import Graph
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, graph_only_requested, mk_app
from projects.object_detection.nodes import FaceInference, FaceDecode, FaceDisplay
from common.nodes import CameraCapture, ImageFrameClock, Rgb565CenterCrop, Rgb888ToGrayInt8, NonMaximumSuppression

# Fixed color for this project's ai_layer/model.pte; all its methods share it.
# Keep this assignment stable and distinct from the other projects' PTE colors.
PTE_COLOR = '#C62828'
GRAPH_STYLE = GraphStyle({
    **dict.fromkeys(('network',), PTE_COLOR),
    **dict.fromkeys(('camera', 'display'), DRIVER_COLOR),
})


def make_graph():
    graph=Graph()
    clock = ImageFrameClock('clock')
    camera = CameraCapture('camera')
    crop = Rgb565CenterCrop('crop', 192, 192, 'detectionRgbPool')
    gray = Rgb888ToGrayInt8('gray', 'detectionGrayPool')
    network = FaceInference('network', 'detectionHeadPool')
    decode = FaceDecode('decode', 'detectionBoxPool')
    nms = NonMaximumSuppression('nms', 540, .45, 'detectionBoxPool')
    display = FaceDisplay('display')
    graph.connect(clock['oev0'], camera['iev0'])
    graph.connect(camera['oev0'], crop['iev0'])
    graph.connect(crop['oev0'], gray['iev0'])
    graph.connect(crop['oev0'], display['iev0'])
    graph.connect(gray['oev0'], network['iev0'])
    graph.connect(network['oev0'], decode['iev0'])
    graph.connect(decode['oev0'], nms['iev0'])
    graph.connect(nms['oev0'], display['iev1'])
    graph.connect(display['oev0'], clock['iev0'])
    return graph

def generate(graph_only=False):
    config = configuration()
    config.appConfigCName = 'detection_image_config.hpp'
    return mk_app(make_graph(), Path(__file__).resolve().parent/'generated',
        style=GRAPH_STYLE, graph_only=graph_only, config=config,
        globals=dict(DETECTION_IMAGE_SIZE=192, DETECTION_FRAME_PERIOD_MS=200), runtime=dict(
        CMSISSTREAM_EVENT_QUEUE_LENGTH=4,
        CMSISSTREAM_EVT_THREAD_STACK_SIZE=16384,
        CMSISSTREAM_STREAM_THREAD_STACK_SIZE=4096,
        CMSISSTREAM_EVT_NORMAL_PRIORITY='osPriorityHigh',
        CMSISSTREAM_NB_MAX_EVENTS=8,
        CMSISSTREAM_NB_MAX_BUFS=6),source_notice='// Copyright 2026 Arm Limited and/or its affiliates.\n// SPDX-License-Identifier: Apache-2.0\n')

if __name__=='__main__': generate(graph_only=graph_only_requested())
