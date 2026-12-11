# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from .SdsPictureSource import SdsPictureSource


class SDSCamera(SdsPictureSource):
    """Publish a typed image on request from SDS Playback or live camera Record."""

    usesSdsSession = True

    def __init__(self, name, params):
        """Bind an application-owned SDSCameraParams expression."""
        super().__init__(name, params, identified=True)
