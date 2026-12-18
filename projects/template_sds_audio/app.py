# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the Alif DevKit-E8 SDS audio playback graph."""

from pathlib import Path
import sys

PROJECT = Path(__file__).resolve().parent
sys.path.insert(0, str(PROJECT.parents[1]))

from cmsis_stream.cg.scheduler import CType, Graph, SINT16

from common.nodes import SdsEventSink, SdsSource
from common.stream_graph import DRIVER_COLOR, GraphStyle, configuration, graph_only_requested, mk_app
from projects.template_sds_audio.nodes import (
    AudioDcRemoval, AudioIdentity, EthosInversion, PlaybackLCD, SendToNode,
)


RATE = 8000
SAMPLES = 80


def playback_graph():
    """Connect each recorded frame to the inference worker and the output branches."""
    graph = Graph()
    pcm = CType(SINT16)
    replay = SdsSource("replay", pcm, SAMPLES, sample_rate=RATE,
                       frames_per_record=SAMPLES, identified=True)
    remove_dc = AudioDcRemoval("remove_dc", pcm, SAMPLES, offset=3277)
    send = SendToNode("send", pcm, SAMPLES)
    network = EthosInversion("network")
    identity = AudioIdentity("identity")
    recorder = SdsEventSink("record", recorder=0, block_done=True)
    recorder.params["recordBytes"] = SAMPLES * 2
    lcd = PlaybackLCD("lcd")

    graph.connect(replay["o"], remove_dc["i"])
    graph.connect(remove_dc["o"], send["i"])
    graph.connect(send["oev0"], network["iev0"])
    graph.connect(network["oev0"], identity["iev0"])
    graph.connect(identity["oev0"], recorder["iev0"])
    graph.connect(identity["oev0"], lcd["iev0"])
    graph.connect(recorder["oev0"], send["iev0"])
    return graph


def main():
    mk_app(
        playback_graph(),
        PROJECT / "generated",
        globals={"AUDIO_SAMPLE_RATE": RATE, "AUDIO_FRAME_SAMPLES": SAMPLES},
        runtime={
            "CMSISSTREAM_EVENT_QUEUE_LENGTH": 8,
            "CMSISSTREAM_STREAM_THREAD_STACK_SIZE": 4096,
            "CMSISSTREAM_EVT_THREAD_STACK_SIZE": 16384,
            "CMSISSTREAM_STREAM_THREAD_PRIORITY": "osPriorityAboveNormal",
            "CMSISSTREAM_EVT_NORMAL_PRIORITY": "osPriorityNormal",
        },
        config=configuration(),
        style=GraphStyle({"replay": DRIVER_COLOR, "record": DRIVER_COLOR,
                          "lcd": DRIVER_COLOR, "network": "#7353A5"}),
        graph_only=graph_only_requested(),
        run_control=True,
        flat_json=True,
        source_notice="// Copyright 2026 Arm Limited and/or its affiliates.\n"
                      "// SPDX-License-Identifier: Apache-2.0\n",
    )


if __name__ == "__main__":
    main()
