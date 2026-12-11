# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the SPAN SDS picture replay and display graph."""

from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import Graph
from common.nodes import SdsEventSink, SdsPictureSource
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, graph_only_requested, mk_app
from projects.span.nodes import SpanDisplay, SpanStitch, SpanTiles, SpanUpscale


def make_graph():
    graph = Graph()
    replay = SdsPictureSource("replay", "spanReplayParams", identified=True)
    tiles = SpanTiles("tiles")
    upscale = SpanUpscale("upscale")
    stitch = SpanStitch("stitch")
    record = SdsEventSink("record", "spanRecordParams", identified=True)
    display = SpanDisplay("lcd")
    graph.connect(replay["oev0"], tiles["iev0"])
    graph.connect(replay["oev1"], tiles["iev1"])
    graph.connect(tiles["oev0"], upscale["iev0"])
    graph.connect(upscale["oev0"], stitch["iev0"])
    graph.connect(stitch["oev0"], record["iev0"])
    graph.connect(stitch["oev0"], display["iev0"])
    graph.connect(stitch["oev1"], tiles["iev2"])
    return graph


if __name__ == "__main__":
    config = configuration()
    config.appConfigCName = "span_app_config.hpp"
    mk_app(
        make_graph(),
        PROJECT / "generated",
        globals={},
        runtime={
            "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 32768,
            "CMSISSTREAM_EVENT_QUEUE_LENGTH": 4,
            "CMSISSTREAM_EVT_LOW_PRIORITY": "osPriorityNormal",
        },
        config=config,
        style=GraphStyle({"upscale": "#3A6088", "replay": DRIVER_COLOR,
                          "record": DRIVER_COLOR, "lcd": DRIVER_COLOR}),
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n",
        graph_only=graph_only_requested(),
        flat_json=True,
    )
