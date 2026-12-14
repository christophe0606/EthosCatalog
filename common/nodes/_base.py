# SPDX-License-Identifier: Apache-2.0
from functools import cached_property
from types import SimpleNamespace


def sample_count(value):
    if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
        raise ValueError('Sample counts must be positive integers')
    return value

class ProjectNode:
    folder = "../../../common/nodes_impl/c"
    params_c_types = {}
    needsHardware = False
    needsStreamRunState = False

    @property
    def typeName(self):
        return type(self).__name__

    @cached_property
    def params(self):
        """Keep attribute-style parameter defaults local to this node."""
        return SimpleNamespace()

    def parameters(self):
        """Pass the node's complete C parameter struct from AppParams."""
        self.addVariableArg(f"params->{self.nodeName}")


SDS_NODE_FOLDER = f"{ProjectNode.folder}/sds_nodes"
