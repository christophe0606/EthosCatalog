# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the RetinaFace camera and SDS demo graph."""

from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import Graph
from common.stream_graph import DRIVER_COLOR, GraphStyle, graph_only_requested, mk_app
from projects.retinaface.nodes import Capture, Decode, Display, Inference, Preprocess


def make_graph():
    graph = Graph()
    capture = Capture("capture")
    preprocess = Preprocess("preprocess")
    inference = Inference("inference")
    decode = Decode("decode")
    display = Display("display")
    graph.connect(capture.o, preprocess.i)
    graph.connect(preprocess.o, inference.i)
    graph.connect(inference.o, decode.i)
    graph.connect(decode.o, display.i)
    return graph


if __name__ == "__main__":
    mk_app(
        make_graph(), PROJECT / "generated", globals={},
        runtime={
            "CMSISSTREAM_EVENT_QUEUE_LENGTH": 4,
            "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 4096,
            "CMSISSTREAM_STREAM_THREAD_STACK_SIZE": 16384,
            "CMSISSTREAM_STREAM_THREAD_PRIORITY": "osPriorityNormal",
        },
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n",
        style=GraphStyle({"capture": DRIVER_COLOR, "display": DRIVER_COLOR,
                          "inference": "#7353A5"}),
        graph_only=graph_only_requested(), run_control=True,
    )
