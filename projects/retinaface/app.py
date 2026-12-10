# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Select the SDS or camera input for the RetinaFace demo in generated/."""

import argparse
from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
GENERATED = PROJECT / "generated"
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import Graph
from common.nodes import CameraCapture, ImageFrameClock, SdsPictureSource
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, mk_app
from projects.retinaface.nodes import Display, Inference, Preprocess


def make_graph(sds=True):
    graph = Graph()
    clock = ImageFrameClock("clock")
    capture = SdsPictureSource("capture", "retinafaceReplayParams", identified=True) if sds else CameraCapture("capture")
    preprocess = Preprocess("preprocess", "retinafacePicturePool", sds=sds)
    inference = Inference("inference", "retinafaceBoxPool")
    display = Display("display")
    graph.connect(clock["oev0"], capture["iev0"])
    graph.connect(capture["oev0"], preprocess["iev0"])
    if sds:
        graph.connect(capture["oev1"], preprocess["iev1"])
    graph.connect(preprocess["oev0"], inference["iev0"])
    graph.connect(preprocess["oev0"], display["iev0"])
    graph.connect(inference["oev0"], display["iev1"])
    graph.connect(display["oev0"], clock["iev0"])
    return graph


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("sds", "camera"),
                        help="Demo input to generate (default: sds).")
    parser.add_argument("--graph-only", action="store_true",
                        help="Redraw the currently generated graph without regenerating firmware files.")
    args = parser.parse_args()
    mode = args.mode or "sds"
    if args.graph_only:
        sizes = GENERATED / "app_sizes.h"
        if not sizes.is_file():
            parser.error("Generate a firmware graph before redrawing it.")
        settings = sizes.read_text().splitlines()
        if "#define RETINAFACE_GRAPH_USES_SDS 1" in settings:
            mode = "sds"
        elif "#define RETINAFACE_GRAPH_USES_SDS 0" in settings:
            mode = "camera"
        else:
            parser.error("Regenerate the firmware graph to record which mode is active.")
        if args.mode and args.mode != mode:
            parser.error("Omit --graph-only to switch modes.")

    sds = mode == "sds"
    config = configuration()
    config.appConfigCName = "retinaface_image_config.hpp"
    mk_app(make_graph(sds), GENERATED, globals={"RETINAFACE_GRAPH_USES_SDS": int(sds)}, runtime={
        "CMSISSTREAM_EVENT_QUEUE_LENGTH": 4,
        "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 16384,
        "CMSISSTREAM_STREAM_THREAD_STACK_SIZE": 4096,
        "CMSISSTREAM_EVT_NORMAL_PRIORITY": "osPriorityNormal",
    }, config=config,
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n",
        style=GraphStyle({"capture": DRIVER_COLOR, "display": DRIVER_COLOR,
                              "inference": "#7353A5"}),
        graph_only=args.graph_only, run_control=True)


if __name__ == "__main__":
    main()
