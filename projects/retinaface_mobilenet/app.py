# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the RetinaFace demo for SDS replay, live camera, or camera recording."""

import argparse
from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
GENERATED = PROJECT / "generated"
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import Graph
from common.nodes import (CameraCapture, ImageFrameClock, SdsPicturePlaybackStop,
                          SdsPictureSink, SdsPictureSource)
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, graph_variant_requested, mk_app
from projects.retinaface_mobilenet.nodes import Display, Inference, Postprocess, Preprocess


def make_graph(sds=False, record=False):
    graph = Graph()
    clock = ImageFrameClock("clock")
    capture = SdsPictureSource("capture", identified=True) if sds else CameraCapture("capture")
    preprocess = Preprocess("preprocess", sds=sds)
    inference = Inference("inference")
    postprocess = Postprocess("postprocess")
    display = Display("display")
    graph.connect(clock["oev0"], capture["iev0"])
    graph.connect(capture["oev0"], preprocess["iev0"])
    if sds:
        stop = SdsPicturePlaybackStop("playback_stop")
        graph.connect(capture["oev1"], stop["iev0"])
    if record:
        recorder = SdsPictureSink("record", identified=True, preserve_source_timeslot=True)
        graph.connect(preprocess["oev0"], recorder["iev0"])
    graph.connect(preprocess["oev0"], display["iev0"])
    graph.connect(preprocess["oev0"], inference["iev0"])
    graph.connect(inference["oev0"], postprocess["iev0"])
    graph.connect(postprocess["oev0"], display["iev1"])
    graph.connect(display["oev0"], clock["iev0"])
    return graph


def main():
    modes = ("sds", "camera", "record")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", dest="variant", choices=modes,
                        help="Demo graph to generate (default: camera).")
    mode, graph_only = graph_variant_requested(parser, GENERATED, variants=modes, default="camera")
    config = configuration()
    config.appConfigCName = "retinaface_image_config.hpp"
    mk_app(make_graph(sds=mode == "sds", record=mode == "record"), GENERATED, globals={}, runtime={
        "CMSISSTREAM_EVENT_QUEUE_LENGTH": 4,
        "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 16384,
        "CMSISSTREAM_STREAM_THREAD_STACK_SIZE": 4096,
        "CMSISSTREAM_EVT_NORMAL_PRIORITY": "osPriorityNormal",
    }, config=config,
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n",
        style=GraphStyle({"capture": DRIVER_COLOR, "display": DRIVER_COLOR, "record": DRIVER_COLOR,
                              "inference": "#7353A5"}),
        graph_only=graph_only, run_control=True, variant=mode, flat_json=True)


if __name__ == "__main__":
    main()
