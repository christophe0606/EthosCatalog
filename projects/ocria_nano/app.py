# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the event-only OCRia-nano SDS playback application."""

from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import Graph
from common.nodes import ImageFrameClock, SdsPicturePlaybackStop, SdsPictureSink, SdsPictureSource
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, graph_only_requested, mk_app
from projects.ocria_nano.nodes import (
    OcriaBoxes,
    OcriaDisplay,
    OcriaLines,
    OcriaMethod,
    OcriaPack,
    OcriaRecord,
)


def make_graph():
    """Read the next image only after the current page is displayed and recorded."""
    graph = Graph()
    clock = ImageFrameClock("clock")
    capture = SdsPictureSource("capture", identified=True)
    stop = SdsPicturePlaybackStop("playback_stop")
    pack = OcriaPack("pack")
    detect = OcriaMethod("detect", method=0)
    boxes = OcriaBoxes("boxes")
    lines = OcriaLines("lines")
    recognize = OcriaMethod("recognize", method=1)
    display = OcriaDisplay("display")
    record = OcriaRecord("record")
    record_image = SdsPictureSink("record_image", recorder=1, frame_done=True)

    graph.connect(clock["oev0"], capture["iev0"])
    graph.connect(capture["oev1"], stop["iev0"])
    graph.connect(capture["oev0"], pack["iev0"])
    graph.connect(pack["oev0"], detect["iev0"])
    graph.connect(detect["oev0"], boxes["iev0"])
    graph.connect(boxes["oev0"], pack["iev1"])
    graph.connect(boxes["oev1"], lines["iev0"])
    graph.connect(lines["oev0"], recognize["iev0"])
    graph.connect(recognize["oev0"], lines["iev1"])
    graph.connect(lines["oev1"], display["iev0"])
    graph.connect(display["oev0"], record_image["iev0"])
    graph.connect(record_image["oev0"], display["iev1"])
    graph.connect(display["oev1"], record["iev0"])
    graph.connect(record["oev0"], clock["iev0"])
    return graph


def main():
    mk_app(
        make_graph(),
        PROJECT / "generated",
        globals={},
        runtime={
            "CMSISSTREAM_EVENT_QUEUE_LENGTH": 4,
            "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 16384,
            "CMSISSTREAM_STREAM_THREAD_STACK_SIZE": 4096,
            "CMSISSTREAM_EVT_NORMAL_PRIORITY": "osPriorityNormal",
        },
        config=configuration(),
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n",
        style=GraphStyle({
            "capture": DRIVER_COLOR,
            "display": DRIVER_COLOR,
            "record": DRIVER_COLOR,
            "record_image": DRIVER_COLOR,
            "detect": "#7353A5",
            "recognize": "#7353A5",
        }),
        graph_only=graph_only_requested(),
        run_control=True,
        flat_json=True,
    )


if __name__ == "__main__":
    main()
