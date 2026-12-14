# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the Rock Paper Scissors SDS playback or camera recorder graph."""

import argparse
from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
GENERATED = PROJECT / "generated"
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import Graph
from common.nodes import (
    CameraCapture, ImageFrameClock, Rgb565CenterCrop, Rgb565RotateClockwise,
    SdsEventSink, SdsPicturePlaybackStop, SdsPictureSink, SdsPictureSource,
)
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, graph_variant_requested, mk_app
from projects.rock_paper_scissors.nodes import RpsDisplay, RpsInference


def connect_classification(graph, frames, clock):
    inference = RpsInference("inference")
    display = RpsDisplay("display")
    graph.connect(frames, inference["iev0"])
    graph.connect(frames, display["iev0"])
    for index, name in enumerate(("ml_out", "ml_result", "ml_raw_output")):
        recorder = SdsEventSink(name, recorder=index)
        graph.connect(inference[f"oev{index}"], recorder["iev0"])
    graph.connect(inference["oev1"], display["iev1"])
    graph.connect(display["oev0"], clock["iev0"])


def playback_graph():
    graph = Graph()
    clock = ImageFrameClock("clock")
    replay = SdsPictureSource("replay", identified=True, max_gap_ms=250)
    stop = SdsPicturePlaybackStop("playback_stop")
    graph.connect(clock["oev0"], replay["iev0"])
    graph.connect(replay["oev1"], stop["iev0"])
    connect_classification(graph, replay["oev0"], clock)
    return graph


def recorder_graph():
    graph = Graph()
    clock = ImageFrameClock("clock")
    camera = CameraCapture("camera")
    rotate = Rgb565RotateClockwise("rotate_clockwise")
    crop = Rgb565CenterCrop("center_crop_resize", 224, 224, resize=True)
    # These indices follow the output endpoint table in hardware_params.cpp.
    camera_record = SdsPictureSink("camera_record", recorder=3, preserve_source_timeslot=True)
    ml_in = SdsPictureSink("ml_in", recorder=4, preserve_source_timeslot=True)
    graph.connect(clock["oev0"], camera["iev0"])
    graph.connect(camera["oev0"], rotate["iev0"])
    graph.connect(rotate["oev0"], camera_record["iev0"])
    graph.connect(rotate["oev0"], crop["iev0"])
    graph.connect(crop["oev0"], ml_in["iev0"])
    connect_classification(graph, crop["oev0"], clock)
    return graph


def main():
    modes = ("playback", "recorder")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", dest="variant", choices=modes, help="Graph to generate (default: playback).")
    mode, graph_only = graph_variant_requested(parser, GENERATED, variants=modes, default="playback")
    graph = playback_graph() if mode == "playback" else recorder_graph()
    mk_app(graph, GENERATED, globals={}, runtime={
        "CMSISSTREAM_EVENT_QUEUE_LENGTH": 8,
        "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 16384,
        "CMSISSTREAM_STREAM_THREAD_STACK_SIZE": 4096,
        "CMSISSTREAM_EVT_NORMAL_PRIORITY": "osPriorityNormal",
    }, config=configuration(), run_control=True, graph_only=graph_only, variant=mode, flat_json=True,
        style=GraphStyle({"replay": DRIVER_COLOR, "display": DRIVER_COLOR, "inference": "#7353A5",
                          "ml_out": DRIVER_COLOR, "ml_result": DRIVER_COLOR, "ml_raw_output": DRIVER_COLOR,
                          "camera": DRIVER_COLOR, "camera_record": DRIVER_COLOR, "ml_in": DRIVER_COLOR}),
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n")


if __name__ == "__main__":
    main()
