# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Exercise a mixed CPU/Ethos multi-method PTE through the real serializer."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import clayer, components, export_model, operator_components, pack_operator_components


class ModelExport(unittest.TestCase):
    def test_new_operator_families_and_cmsis_nn_dependencies(self):
        import yaml

        (ROOT / "tmp").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / "tmp") as directory:
            pack = Path(directory)
            (pack / "fixture.pdsc").write_text("""<package>
              <conditions>
                <condition id="depthwise"><require condition="nn-kernel"/></condition>
                <condition id="nn-kernel"><require condition="CMSIS-NN"/></condition>
              </conditions>
              <components>
                <component Cgroup="ExecuTorch Operators" Csub="Portable device_copy"/>
                <component Cgroup="ExecuTorch Operators" Csub="Portable native_batch_norm"/>
                <component Cgroup="ExecuTorch Operators" Csub="Quantized dequantize"/>
                <component Cgroup="ExecuTorch Operators" Csub="Cortex-M quantized_dw_conv2d" condition="depthwise"/>
                <component Cgroup="ExecuTorch" Csub="Portable unrelated"/>
              </components>
            </package>""", encoding="utf-8")
            available, required_nn = pack_operator_components(pack)
            operators = operator_components([
                "et_copy::_h2d_copy.out", "aten::_native_batch_norm_legit_no_training",
                "quantized_decomposed::dequantize_per_token", "cortex_m::quantized_depthwise_conv2d",
            ], available)
            self.assertEqual(operators, ["Cortex-M quantized_dw_conv2d", "Portable device_copy",
                                         "Portable native_batch_norm", "Quantized dequantize"])
            self.assertEqual(required_nn, {"Cortex-M quantized_dw_conv2d"})
            with self.assertRaisesRegex(ValueError, "aten::unrelated"):
                operator_components(["aten::unrelated"], available)

            layer = yaml.safe_load(clayer({"name": "Test"}, ["Runtime"], operators, "1.6.0", pack=pack))["layer"]
            self.assertIn({"pack": "ARM::CMSIS-NN"}, layer["packs"])
            self.assertIn({"component": "CMSIS:NN Lib"}, layer["components"])
            self.assertIn({"ARM_NN_ENABLE_F32": 1}, layer["define"])
            self.assertIn({"ARM_NN_ENABLE_F16": 1}, layer["define"])
            layer = yaml.safe_load(clayer({"name": "Test"}, ["Runtime"], operators[1:], "1.6.0", pack=pack))["layer"]
            self.assertEqual(layer["packs"], [{"pack": "PyTorch::ExecuTorch@1.6.0"}])

    def test_named_cpu_and_ethos_methods_survive_serialization(self):
        import torch
        from executorch.backends.arm.ethosu import EthosUCompileSpec
        from executorch.backends.arm.quantizer import EthosUQuantizer, get_symmetric_a16w8_quantization_config
        from executorch.exir._serialize._program import deserialize_pte_binary
        from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

        class Gain(torch.nn.Module):
            def forward(self, value):
                return value * 2.0

        class Lookup(torch.nn.Module):
            def __init__(self):
                super().__init__()
                self.register_buffer("table", torch.arange(36, dtype=torch.float32).reshape(3, 12))

            def forward(self, token):
                embedded = torch.nn.functional.embedding(token, self.table)
                pooled = torch.nn.functional.adaptive_avg_pool2d(embedded.reshape(1, 1, 3, 4), (2, 3))
                return torch.softmax(embedded, dim=-1).clone(), pooled

        spec = EthosUCompileSpec(target="ethos-u85-256", system_config="Ethos_U85_SRAM_OSPI",
                                memory_mode="Shared_Sram", config_ini=str(ROOT / ".cmsis/ensemble_vela.ini"))
        sample = torch.linspace(-1, 1, 16).reshape(1, 1, 16, 1)
        graph = torch.export.export(Gain(), (sample,)).module(check_guards=False)
        quantizer = EthosUQuantizer(spec)
        quantizer.set_global(get_symmetric_a16w8_quantization_config(epsilon=2**-24))
        prepared = prepare_pt2e(graph, quantizer)
        prepared(sample)
        quantized = torch.export.export(convert_pt2e(prepared, fold_quantize=True), (sample,))
        lookup = torch.export.export(Lookup(), (torch.tensor([1]),))
        programs = {"backbone": quantized, "text_embedding": lookup}
        (ROOT / "tmp").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / "tmp") as directory:
            # Keep FlatBuffer compiler scratch files inside the test workspace.
            with patch.object(tempfile, "tempdir", directory):
                inspected = []
                payload, delegates = export_model(programs, spec, cpu_methods=("text_embedding",),
                                                  inspection_callback=lambda edge: inspected.append(edge.methods))
                decoded = deserialize_pte_binary(payload).program
                self.assertEqual({plan.name for plan in decoded.execution_plan}, set(programs))
                plans = {plan.name: plan for plan in decoded.execution_plan}
                self.assertEqual(len(plans["backbone"].delegates), 1)
                self.assertEqual(len(plans["text_embedding"].delegates), 0)
                self.assertEqual(delegates, 1)
                self.assertEqual(inspected, [set(programs)])
                pack = Path(directory) / "pack"
                pack.mkdir()
                # Pack component names can differ from serialized operator names.
                (pack / "fixture.pdsc").write_text("<components>" + "".join(
                    f'<component Cgroup="ExecuTorch Operators" Csub="{name}"/>' for name in
                    ("Portable embedding", "Portable softmax", "Portable clone_dim_order",
                     "Portable clone", "Portable view_copy", "Portable adaptive_avg_pool2d",
                     "Quantized quantize", "Quantized dequantize")
                ) + "</components>")
                _, operators = components(payload, pack)
                self.assertIn("Portable embedding", operators)
                self.assertIn("Portable softmax", operators)
                self.assertIn("Portable adaptive_avg_pool2d", operators)
                # A project DataLoader must see real backend segments, while
                # the same runtime operators and learned delegate bytes survive.
                segmented, segment_delegates = export_model(
                    programs, spec, cpu_methods=("text_embedding",),
                    extract_delegate_segments=True)
                from executorch.exir._serialize._program import _get_extended_header
                from executorch.exir._serialize._flatbuffer_program import _flatbuffer_to_program
                from executorch.exir.schema import DataLocation
                header = _get_extended_header(segmented)
                raw = _flatbuffer_to_program(segmented[:header.program_size])
                self.assertEqual(segment_delegates, delegates)
                self.assertTrue(any(d.processed.location == DataLocation.SEGMENT
                                    for plan in raw.execution_plan for d in plan.delegates))
                self.assertTrue(all(d.processed.location == DataLocation.INLINE
                                    for plan in decoded.execution_plan for d in plan.delegates))
                restored = deserialize_pte_binary(segmented).program
                self.assertEqual([bytes(v.data) for v in restored.backend_delegate_data],
                                 [bytes(v.data) for v in decoded.backend_delegate_data])
                self.assertEqual(components(segmented, pack)[1], operators)
                import importlib.util
                module_spec = importlib.util.spec_from_file_location(
                    "midi_ddsp_inspect_program", ROOT/"projects/midi_ddsp/model/inspect_program.py")
                inspector = importlib.util.module_from_spec(module_spec)
                module_spec.loader.exec_module(inspector)
                segment_path = Path(directory)/'segmented.pte'
                segment_path.write_bytes(segmented)
                segment_report = inspector.inspect(segment_path)
                stored = segment_report['methods']['backbone']['delegates'][0]
                self.assertEqual(stored['location'], 'segment')
                self.assertGreaterEqual(stored['file_offset'], segment_report['program_bytes'])
                inline_path = Path(directory)/'inline.pte'
                inline_path.write_bytes(payload)
                inline_report = inspector.inspect(inline_path)
                original = inline_report['methods']['backbone']['delegates'][0]
                self.assertEqual(original['location'], 'inline')
                for key in ('bytes', 'scratch_bytes', 'weight_bytes', 'command_bytes'):
                    self.assertEqual(stored[key], original[key])
                (pack / "fixture.pdsc").write_text(
                    '<component Cgroup="ExecuTorch Operators" Csub="Portable embedding"/>')
                with self.assertRaisesRegex(ValueError, "_softmax"):
                    components(payload, pack)
                legacy, legacy_delegates = export_model(quantized, spec)
                legacy_plan = deserialize_pte_binary(legacy).program.execution_plan
                self.assertEqual([plan.name for plan in legacy_plan], ["forward"])
                self.assertEqual(legacy_delegates, 1)
                external, external_delegates = export_model(quantized, spec, alloc_graph_input=False)
                external_plan = deserialize_pte_binary(external).program.execution_plan[0]
                self.assertEqual(external_delegates, 1)
                self.assertIsNotNone(legacy_plan[0].values[legacy_plan[0].inputs[0]].val.allocation_info)
                self.assertIsNone(external_plan.values[external_plan.inputs[0]].val.allocation_info)
                self.assertIsNotNone(external_plan.values[external_plan.outputs[0]].val.allocation_info)
                with self.assertRaisesRegex(ValueError, "Unknown CPU-only methods"):
                    export_model(programs, spec, cpu_methods=("typo",))
                with self.assertRaisesRegex(ValueError, "text_embedding"):
                    export_model({"text_embedding": lookup}, spec)


if __name__ == "__main__":
    unittest.main()
