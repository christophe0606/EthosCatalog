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
from common.stream_graph import configuration
from common.nodes import FFT, SlidingBuffer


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
