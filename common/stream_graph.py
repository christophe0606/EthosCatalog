# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Shared graph conventions and generated configuration for this solution."""
from pathlib import Path
import argparse
import json
import re
import subprocess
import sys
from cmsis_stream.cg.scheduler import Configuration, Style


# Shared visual convention; applications explicitly select their driver nodes.
DRIVER_COLOR = '#8B4513'
_GRAPH_CONFIG = 'graph_config.json'


class GraphStyle(Style):
    """White rectangles with application-supplied border and label colors.

    Keys are node instance names, including event-only nodes. The application
    owns the assignment, so styling never depends on scheduling order or on
    runtime properties such as needsHardware (which also applies to models).
    """

    def __init__(self, node_colors=None):
        super().__init__({'node_color': 'white', 'node_boundary_color': 'black'})
        self.node_colors = dict(node_colors or {})

    def node_boundary_color(self, node):
        return self.node_colors.get(node.nodeName, super().node_boundary_color(node))

    def node_label_color(self, node):
        return self.node_colors.get(node.nodeName, super().node_label_color(node))


def _add_graph_only_option(parser):
    parser.add_argument('--graph-only', action='store_true',
                        help='Update only app.dot, app.png and app.pdf; preserve generated firmware files.')


def graph_only_requested():
    """Parse the common command-line option used by single-variant projects."""
    parser = argparse.ArgumentParser(description='Generate the CMSIS Stream application.')
    _add_graph_only_option(parser)
    return parser.parse_args().graph_only


def graph_variant_requested(parser, output, *, variants, default):
    """Resolve the parser's variant argument, or recover the last generated variant for a redraw."""
    _add_graph_only_option(parser)
    args = parser.parse_args()
    if not args.graph_only:
        return args.variant or default, False

    config = Path(output) / _GRAPH_CONFIG
    try:
        variant = json.loads(config.read_text(encoding='utf-8'))['variant']
    except (OSError, ValueError, KeyError, TypeError):
        parser.error('Generate the firmware graph before redrawing it. Its variant metadata is missing or invalid.')
    if variant not in variants:
        parser.error(f'Generated graph variant {variant!r} is unsupported. Regenerate the firmware graph.')
    if args.variant is not None and args.variant != variant:
        parser.error(f'The generated graph uses {variant!r}. Omit --graph-only to switch variants.')
    return variant, True


def _space_dot_sample_labels(dot_text):
    """Keep sample counts next to the ports in horizontal CMSIS Stream graphs."""
    # Remove this workaround when the CMSIS Stream DOT template sets endpoint spacing.
    if ('rankdir=LR' not in dot_text or ',taillabel=' not in dot_text
            or re.search(r'\blabel(?:angle|distance)\s*=', dot_text)):
        return dot_text
    # Leave room for the edge's type label between the two endpoint labels.
    if not re.search(r'\branksep\s*=', dot_text):
        dot_text = dot_text.replace('    rankdir=LR\n', '    rankdir=LR\n    ranksep=0.85\n', 1)
    return dot_text.replace('    edge [', '    edge [labeldistance=2.6,labelangle=-25,', 1)


def render_graph(scheduling, output, config, style=None):
    """Render the scheduled graph without generating any firmware files."""
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    dot = output/'app.dot'
    with dot.open('w') as f:
        scheduling.graphviz(f, config=config, style=style if style is not None else GraphStyle())
    # The upstream DOT template leaves trailing spaces in edges.
    dot_text = '\n'.join(line.rstrip() for line in dot.read_text().splitlines()) + '\n'
    dot.write_text(_space_dot_sample_labels(dot_text))
    # Render the same diagram as a PDF and a thumbnail bounded by 320 x 240 px.
    for format, options in (('pdf', []), ('png', ['-Gsize=4,3', '-Gdpi=80'])):
        try:
            subprocess.run(['dot', f'-T{format}', *options, str(dot),
                            '-o', str(output/f'app.{format}')],
                           check=True, capture_output=True, text=True)
        except (OSError, subprocess.CalledProcessError) as error:
            print(f'Warning: Graphviz {format.upper()} generation failed; app.dot is available: {error}', file=sys.stderr)

def configuration():
    conf = Configuration()
    conf.CMSISDSP = False
    conf.asynchronous = False
    conf.horizontal = True
    conf.nodeIdentification = True
    conf.schedName = "scheduler_app"
    conf.schedulerCFileName = "scheduler_app"
    conf.memoryOptimization = True
    conf.appConfigCName = "app_config.hpp"
    conf.appNodesCName = "AppNodes.hpp"
    conf.cOptionalInitArgs = ["AppParams *params"]
    conf.prefix = "stream_app_"
    return conf

def mk_app(graph, output, globals, runtime, config=None, source_notice='',
           style=None, graph_only=False, run_control=False, *, variant=None, flat_json=False):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    conf = config or configuration()
    scheduling = graph.computeSchedule(config=conf)
    if graph_only:
        render_graph(scheduling, output, conf, style)
        return scheduling
    if variant is not None:
        # An interrupted generation must not advertise the previous variant.
        (output / _GRAPH_CONFIG).unlink(missing_ok=True)
    json_output = output if flat_json else output / 'json'
    json_output.mkdir(exist_ok=True)
    nodes = scheduling.allNodes
    includes = sorted({f'{n.folder}/{n.typeName}.hpp' for n in nodes if hasattr(n, "folder")})
    (output / "AppNodes.hpp").write_text(source_notice + '// Generated by app.py.\n#pragma once\n' + ''.join(f'#include "{h}"\n' for h in includes))
    fields, initializers, members, hardware = [], [], [], []
    if any(getattr(node, 'needsSharedHardware', False) for node in nodes):
        members.append('    HardwareParams hardware;')
        initializers.append('    .hardware = {0},')
        hardware.append('    appParams.hardware = *params;')
    if run_control:
        members.append('    struct StreamRunState *run;')
        initializers.append('    .run = 0,')
    parameter_types = {}
    for node in nodes:
        params = getattr(node, 'params', {})
        hw = getattr(node, 'needsHardware', False)
        if not params and not hw:
            continue
        typename = node.typeName + 'Params'
        entries = ['    HardwareParams hw_;'] if hw else []
        entries += [f'    {"float" if isinstance(v, float) else "int32_t"} {k};' for k,v in params.items()]
        if typename in parameter_types and parameter_types[typename] != entries:
            raise ValueError(f'Inconsistent parameter layout for {typename}')
        if typename not in parameter_types:
            fields.append('typedef struct {\n' + '\n'.join(entries) + f'\n}} {typename};\n')
            parameter_types[typename] = entries
        members.append(f'    {typename} {node.nodeName};')
        values = [f'        .{k} = {v}{"f" if isinstance(v, float) else ""},' for k,v in params.items()]
        if hw:
            values.insert(0, '        .hw_ = {0},')
            hardware.append(f'    appParams.{node.nodeName}.hw_ = *params;')
        initializers.append(f'    .{node.nodeName} = {{\n' + '\n'.join(values) + '\n    },')
    banner = source_notice + '// Generated by app.py. Do not edit.\n'
    defines = ''.join(f'#define {k} {v}\n' for k,v in globals.items())
    sds_playback = any(getattr(node, 'usesSdsPlayback', False) for node in nodes)
    sds_recorder = any(getattr(node, 'usesSdsRecorder', False) for node in nodes)
    if sds_playback or sds_recorder:
        defines += '#define STREAM_APP_USES_SDS 1\n'
    if any(getattr(node, 'usesSdsSession', False) for node in nodes):
        defines += '#define STREAM_APP_USES_SDS_SESSION 1\n'
    if sds_playback:
        defines += '#define STREAM_APP_USES_SDS_PLAYBACK 1\n'
    if sds_recorder:
        defines += '#define STREAM_APP_USES_SDS_RECORDER 1\n'
        if not sds_playback:
            defines += '#define STREAM_APP_SDS_RECORD_ONLY 1\n'
    if run_control:
        defines += '#define STREAM_APP_RUN_CONTROL 1\n'
    (output/'app_sizes.h').write_text(banner + '#pragma once\n' + defines)
    (output/'stream_settings.h').write_text(banner + '#pragma once\n' + ''.join(f'#define {k} {v}\n' for k,v in runtime.items()))
    (output/'app_params.h').write_text(
        banner
        + '#ifndef APP_PARAMS_H\n'
          '#define APP_PARAMS_H\n\n'
          '#ifdef __cplusplus\n'
          'extern "C" {\n'
          '#endif\n\n'
          '#include <stdint.h>\n'
          '#include "app_sizes.h"\n'
          '#include "hardware_params.h"\n'
        + '\n'.join(fields)
        + '\ntypedef struct {\n'
        + '\n'.join(members)
        + '\n} AppParams;\n'
          'extern AppParams appParams;\n'
          'void app_params_set_hardware(const HardwareParams *params);\n\n'
          '#ifdef __cplusplus\n'
          '}\n'
          '#endif\n\n'
          '#endif /* APP_PARAMS_H */\n'
    )
    (output/'app_params.c').write_text(banner + '#include "app_params.h"\nAppParams appParams = {\n' + '\n'.join(initializers) + '\n};\nvoid app_params_set_hardware(const HardwareParams *params)\n{\n    if (!params) return;\n' + '\n'.join(hardware) + '\n}\n')
    scheduling.ccode(str(output), conf)
    scheduling.genJsonIdentification(str(json_output), conf)
    scheduling.genJsonSelectorsInit(str(json_output), conf)
    # The upstream templates leave trailing spaces in selectors.
    for name in ('scheduler_app.cpp', 'scheduler_app.h'):
        generated = output/name
        code = '\n'.join(line.rstrip() for line in generated.read_text().splitlines()) + '\n'
        if name.endswith('.cpp') and conf.heapAllocation:
            # The SDK free routine deletes allocations without clearing its static pointers.
            # A later partial init must be able to free only the allocations from that attempt.
            code = re.sub(r'^( +)delete ((?:fifos|nodes)\.\w+);$',
                          r'\g<0>\n\1\2 = nullptr;', code, flags=re.MULTILINE)
        generated.write_text(source_notice + code)
    if variant is not None:
        (output / _GRAPH_CONFIG).write_text(json.dumps({'variant': variant}, indent=2) + '\n', encoding='utf-8')
    render_graph(scheduling, output, conf, style)
    print(f'Schedule length = {scheduling.scheduleLength}; FIFO storage = {scheduling.memory} bytes')
    return scheduling
