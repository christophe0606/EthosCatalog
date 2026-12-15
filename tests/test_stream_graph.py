"""Check sample-rate balancing using the production graph and generator."""
from collections import Counter
from contextlib import redirect_stderr
import importlib.util
import io
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
def load_app(project):
    spec = importlib.util.spec_from_file_location(project + '_app', ROOT/'projects'/project/'app.py')
    app = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(app)
    return app

app = load_app('template_mram')
ospi_app = load_app('template_ospi')
from cmsis_stream.cg.scheduler import BaseNode, CType, Graph, SINT16
from common.stream_graph import configuration, mk_app
from common.nodes import FFT, SdsEventSink, SdsSink, SdsSource, SlidingBuffer
from common.nodes._base import ProjectNode


class StreamGraph(unittest.TestCase):
    app = app

    def test_compatible_rates_balance_without_packet_types(self):
        for pcm_samples, executions in ((128, 4), (256, 2), (512, 1), (1024, 1)):
            with self.subTest(pcm_samples=pcm_samples):
                schedule = self.app.make_graph(pcm_samples).computeSchedule(config=configuration())
                counts = Counter(schedule.allNodes[i].nodeName for i in schedule.schedule)
                # At 1024 the converter consumes two microphone firings.
                passes = max(1, pcm_samples//512)
                self.assertEqual(counts['pcm'], executions)
                for name in ('microphone', 'gain', 'sliding', 'fft', 'magnitude', 'send'):
                    self.assertEqual(counts[name], passes)
                self.assertEqual(counts['lcd'], 0)
                self.assertEqual(schedule.scheduleLength, 8*passes+executions)
                for src, dst in schedule.edges:
                    self.assertIn(src.theType.ctype, ('int16_t', 'float'))
                    self.assertEqual(src.theType.ctype, dst.theType.ctype)

    def test_default_graph_memory_and_schedule(self):
        schedule = self.app.make_graph().computeSchedule(config=configuration())
        self.assertEqual(schedule.scheduleLength, 9)
        self.assertEqual(schedule.memory, 16384)

    def test_invalid_dsp_lengths_are_rejected(self):
        for samples in (0, -1, 17, 63, 8192):
            with self.subTest(samples=samples), self.assertRaises(ValueError):
                FFT('fft', samples)
        with self.assertRaises(ValueError):
            SlidingBuffer('history', 512, 256)


class OSPIStreamGraph(StreamGraph):
    app = ospi_app

    def test_application_nodes_are_owned_by_ospi(self):
        for name in ('MicrophoneSource', 'EthosGain', 'SendToLCD', 'LCD'):
            node = getattr(self.app, name)
            self.assertIsNot(node, getattr(app, name))
            self.assertTrue(node.__module__.startswith('projects.template_ospi.nodes.'))
            self.assertEqual(node.folder, '../nodes_impl')


class GraphVariants(unittest.TestCase):
    def test_project_node_parameter_defaults_are_instance_local(self):
        first = ProjectNode()
        second = ProjectNode()
        first.params.outputPool = None
        self.assertIsNone(first.params.outputPool)
        self.assertFalse(hasattr(second.params, 'outputPool'))

    def test_none_defaults_generate_null_pointer_settings(self):
        class PointerSource(ProjectNode, BaseNode):
            params_c_types = {'qualified': 'const uint8_t*', 'type_only': 'uint8_t*'}

            def __init__(self, use_attributes):
                super().__init__('source')
                if use_attributes:
                    self.params.outputPool = None
                    self.params.qualified = None
                    self.params.count = 2
                    self.params.scale = 0.5
                else:
                    self.params = dict(outputPool=None, qualified=None, count=2, scale=0.5)
                self.addEventOutput()
                self.parameters()

        for use_attributes in (False, True):
            with self.subTest(use_attributes=use_attributes), TemporaryDirectory() as folder:
                source = PointerSource(use_attributes)
                sink = SdsEventSink('sink', direct=True)
                graph = Graph()
                graph.connect(source["oev0"], sink["iev0"])
                output = Path(folder)
                with patch('common.stream_graph.render_graph'):
                    mk_app(graph, output, {}, {})
                header = (output / 'app_params.h').read_text()
                settings = (output / 'app_params.c').read_text()
                for member in ('void* outputPool;', 'const uint8_t* qualified;', 'uint8_t* type_only;'):
                    self.assertIn(f'    {member}', header)
                for field in ('outputPool', 'qualified', 'type_only'):
                    self.assertIn(f'.{field} = NULL,', settings)
                self.assertIn('.count = 2,', settings)
                self.assertIn('.scale = 0.5f,', settings)

    def test_managed_sds_run_state_is_part_of_each_node_settings(self):
        sample_type = CType(SINT16)
        for run_control in (False, True):
            with self.subTest(run_control=run_control), TemporaryDirectory() as folder:
                source = SdsSource('source', sample_type, 2, sample_rate=250, frames_per_record=2)
                source.needsSharedHardware = True
                sink = SdsSink('sink', sample_type, 2)
                graph = Graph()
                graph.connect(source.o, sink.i)
                output = Path(folder)
                with patch('common.stream_graph.render_graph'):
                    mk_app(graph, output, {}, {}, run_control=run_control)
                header = (output / 'app_params.h').read_text()
                settings = (output / 'app_params.c').read_text()
                scheduler = (output / 'scheduler_app.cpp').read_text()
                self.assertIn('void app_params_set_run_state(struct StreamRunState *run);', header)
                self.assertIn('appParams.source.run_ = run;', settings)
                self.assertIn('appParams.sink.run_ = run;', settings)
                self.assertEqual('appParams.run_ = run;' in settings, run_control)
                self.assertEqual('struct StreamRunState *run_;' in header, run_control)
                self.assertIn('HardwareParams *hw_;', header)
                self.assertIn('appParams.hw_ = params;', settings)
                self.assertEqual(settings.count('.hw_ = NULL,'), 3)
                self.assertIn('.playback = {\n            .sampleRate = 250,\n'
                              '            .framesPerRecord = 2,\n        },', settings)
                for name in ('source', 'sink'):
                    self.assertIn(f'appParams.{name}.hw_ = params;', settings)
                    self.assertIn(f',params->{name});', scheduler)
                    self.assertNotIn(f'params->{name}.', scheduler)

    def test_redraw_uses_saved_variant_and_preserves_firmware_files(self):
        for project, options, variant, node, mismatch in (
            ('retinaface', ['--mode', 'record'], 'record', 'SdsPictureSink', ['--mode', 'camera']),
            ('rock_paper_scissors', ['--mode', 'recorder'], 'recorder', 'Rgb565CenterCrop',
             ['--mode', 'playback']),
            ('zipformer_small', ['--micro'], 'micro', 'Capture', []),
        ):
            with self.subTest(project=project), TemporaryDirectory() as folder:
                project_app = load_app(project)
                output = Path(folder)
                with patch.object(project_app, 'GENERATED', output), patch('common.stream_graph.render_graph') as render:
                    with patch.object(sys, 'argv', ['app.py', *options]):
                        project_app.main()
                    self.assertEqual(json.loads((output / 'graph_config.json').read_text()), {'variant': variant})
                    if project == 'rock_paper_scissors':
                        self.assertTrue(all(path.is_file() for path in output.iterdir()))
                    firmware = {file: file.read_bytes() for file in output.rglob('*') if file.is_file()}

                    with patch.object(sys, 'argv', ['app.py', '--graph-only']):
                        project_app.main()
                    schedule = render.call_args.args[0]
                    self.assertIn(node, {entry.typeName for entry in schedule.allNodes})
                    if project == 'rock_paper_scissors':
                        nodes = {entry.nodeName for entry in schedule.allNodes}
                        self.assertTrue({'camera_record', 'center_crop_resize', 'inference', 'display', 'ml_out',
                                         'ml_result', 'ml_raw_output'}.issubset(nodes))
                        self.assertEqual(schedule.scheduleLength, 0)
                    self.assertEqual({file: file.read_bytes() for file in firmware}, firmware)

                    if not mismatch:
                        with patch.object(sys, 'argv', ['app.py']):
                            project_app.main()
                        mismatch = ['--micro']
                    with patch.object(sys, 'argv', ['app.py', '--graph-only', *mismatch]), redirect_stderr(io.StringIO()) as stderr:
                        with self.assertRaises(SystemExit):
                            project_app.main()
                    self.assertIn('Omit --graph-only to switch variants', stderr.getvalue())


if __name__ == '__main__':
    unittest.main()
