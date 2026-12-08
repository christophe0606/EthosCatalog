# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from cmsis_stream.cg.scheduler import BaseNode, CType, GenericSink, GenericSource, SINT16
from common.nodes._base import ProjectNode


class LiveNode(ProjectNode):
    folder = '../nodes_impl'
    needsHardware = True


EVENTS = ['asr_window', 'asr_encoded', 'asr_tokens', 'asr_complete', 'asr_predict', 'asr_join', 'asr_drain']


class Capture(LiveNode, GenericSource):
    def __init__(self, name, block):
        GenericSource.__init__(self, name)
        self.addOutput('o', CType(SINT16), block)
        self.parameters()


class FeatureSender(LiveNode, GenericSink):
    def __init__(self, name, block):
        GenericSink.__init__(self, name, identified=True, selectors=EVENTS)
        self.addInput('i', CType(SINT16), block)
        self.addEventInput()
        self.addEventOutput(2)
        self.parameters()


class StreamingEncoder(LiveNode, BaseNode):
    def __init__(self, name):
        BaseNode.__init__(self, name, selectors=EVENTS)
        self.addEventInput()
        self.addEventOutput()
        self.parameters()


class TransducerDecoder(LiveNode, BaseNode):
    def __init__(self, name):
        BaseNode.__init__(self, name, selectors=EVENTS)
        self.addEventInput()
        self.addEventOutput(3)
        self.parameters()


class StatelessPredictor(LiveNode, BaseNode):
    def __init__(self, name):
        BaseNode.__init__(self, name, selectors=EVENTS)
        self.addEventInput()
        self.parameters()


class TransducerJoiner(LiveNode, BaseNode):
    def __init__(self, name):
        BaseNode.__init__(self, name, selectors=EVENTS)
        self.addEventInput()
        self.parameters()


class TranscriptLCD(LiveNode, BaseNode):
    def __init__(self, name):
        BaseNode.__init__(self, name, selectors=EVENTS)
        self.addEventInput(2)
        self.parameters()
