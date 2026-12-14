# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
from ._base import ProjectNode, SDS_NODE_FOLDER


SDS_PARAMS_HEADER = f"{SDS_NODE_FOLDER}/SdsAppParams.h"


class SdsConfiguredNode(ProjectNode):
    """Declare defaults for a shared C SDS settings struct."""

    folder = SDS_NODE_FOLDER
    params_header = SDS_PARAMS_HEADER

    def configure(self, settings, *, pointers=None, direct=False):
        self.needsHardware = not direct
        self.usesSdsSession = not direct
        suffix = "DirectSettings" if direct else "Settings"
        self.params_type_name = f"{self.typeName}{suffix}"
        self.params = {name: value for name, (_, value) in settings.items()}
        self.params_c_types = {name: c_type for name, (c_type, _) in settings.items()}
        self.params_c_types.update(pointers or {})
