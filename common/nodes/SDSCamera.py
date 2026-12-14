# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from .SdsPictureSource import SdsPictureSource


class SDSCamera(SdsPictureSource):
    """Publish a typed image on request from SDS Playback or live camera Record."""

    def __init__(self, name, *, max_gap_ms=0):
        super().__init__(name, identified=True, max_gap_ms=max_gap_ms)
