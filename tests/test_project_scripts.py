# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Behavior checks for project selection, quantized cache reuse and model storage."""
from copy import deepcopy
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import yaml

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import c_array, header, prepare_quantized_model
from quantized_model import cache_provenance, compile_spec, load_quantized_program, mlops_path, model_assets, sha256
from project_config import demo_solution, model_inputs_record, selected_project
import create_ai_layer


class ProjectScripts(unittest.TestCase):
    def test_application_cprojects_reference_their_own_layers(self):
        for config in (ROOT / "projects").glob("*/model/network.yml"):
            directory = config.parents[1]
            solution = yaml.safe_load(demo_solution(directory).read_text())["solution"]
            self.assertEqual(solution["projects"], [{"project": f"{directory.name}.cproject.yml"}])
            project_file = directory / solution["projects"][0]["project"]
            project = yaml.safe_load(project_file.read_text())["project"]
            layers = [item["layer"] for item in project["layers"] if item.get("type") == "AI"]
            self.assertEqual(layers, ["ai_layer/ai_layer.clayer.yml"], str(project_file))

    def test_all_demo_solutions_declare_their_model_inputs(self):
        for solution_file in sorted((ROOT / "projects").glob("*/*.csolution.yml")):
            with self.subTest(solution=solution_file.name):
                solution = yaml.safe_load(solution_file.read_bytes())["solution"]
                model = solution["mlops"]["model"]
                self.assertTrue(model["input"])
                directory = solution_file.parent
                config = directory / model.get("network", "model/network.yml")
                if not config.is_file():
                    self.assertTrue(all(Path(item["file"]).suffix == ".pte" for item in model["input"]))
                    continue
                network = yaml.safe_load(config.read_bytes())["network"]
                expected = yaml.safe_load(model_inputs_record(solution_file, directory, network, config))
                self.assertEqual(model, expected["solution"]["mlops"]["model"])

    def setUp(self):
        (ROOT / "tmp").mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="project-tests-", dir=ROOT / "tmp")
        self.root = Path(self.temp.name)
        self.project = self.root / "projects/another"
        self.project.mkdir(parents=True)
        (self.project / "model").mkdir()
        (self.project / "another.cproject.yml").write_text("project: {}\n")
        self.solution = {
            "projects": [{"project": "projects/another/another.cproject.yml"}],
            "mlops": {"npu": {"type": "Ethos-U85", "macs": 256},
                      "vela": {"ini": str(ROOT / ".cmsis/ensemble_vela.ini"),
                               "system": "Ethos_U85_SRAM_MRAM", "memory": "Shared_Sram"}},
        }
        self.network = deepcopy(yaml.safe_load((ROOT / "projects/template_mram/model/network.yml").read_text())["network"])
        self.network["name"] = "AnotherNetwork"
        self.network["vela"]["ini"] = str(ROOT / ".cmsis/ensemble_vela.ini")
        self.solution_file = self.root / "Selected.csolution.yml"
        self.config_file = self.project / "model/network.yml"
        self.write_config()

    def tearDown(self):
        assert self.root.resolve().is_relative_to((ROOT / "tmp").resolve())
        self.temp.cleanup()

    def write_config(self):
        self.solution_file.write_text(yaml.safe_dump({"solution": self.solution}))
        self.config_file.write_text(yaml.safe_dump({"network": self.network}))
        mlops = self.solution["mlops"]
        vela = mlops["vela"]
        mlops_path(self.solution_file).write_text(yaml.safe_dump({"cbuild-mlops": {
            "npu": mlops["npu"], "model": mlops.get("model", {}),
            "vela": {"ini": vela.get("ini", ".cmsis/ensemble_vela.ini"), "options": "--accelerator-config ethos-u85-256 "
                     f"--system-config {vela['system']} --memory-mode {vela['memory']}"},
        }}))

    def select_model_inputs(self, project_dir):
        inputs = [{"name": "forward",
                   "file": (project_dir / self.network["graph"]).relative_to(self.solution_file.parent).as_posix(),
                   "safetensors": (project_dir / self.network["safetensors"]).relative_to(self.solution_file.parent).as_posix()}]
        inputs.extend({"name": name, "file": (project_dir / asset["file"]).relative_to(self.solution_file.parent).as_posix()}
                      for name, asset in self.network.get("assets", {}).items() if Path(asset["file"]).suffix == ".pte")
        self.solution["mlops"]["model"] = {"input": inputs}
        self.write_config()

    def add_project(self, name, application=True):
        project = self.root / f"projects/{name}/{name}.cproject.yml"
        project.parent.mkdir(parents=True)
        project.write_text("project: {}\n")
        if application:
            (project.parent / "model").mkdir()
            network = deepcopy(self.network)
            network["name"] = name
            (project.parent / "model/network.yml").write_text(yaml.safe_dump({"network": network}))
        self.solution["projects"].append({"project": project.relative_to(self.root).as_posix()})
        self.write_config()
        return project

    def select_contexts(self, *contexts):
        self.solution["target-types"] = [{"type": "DevKit-E8", "target-set": [
            {"set": "Other", "images": [{"project-context": "unselected.Debug"}]},
            {"set": "Selected", "images": [{"project-context": c} for c in contexts]},
        ]}]
        self.write_config()
        settings = self.root / ".vscode/cmsis.json"
        settings.parent.mkdir(exist_ok=True)
        settings.write_text(json.dumps({
            "activeSolution": "../Selected.csolution.yml",
            # Informational activeTarget may lag; targetSet is authoritative.
            "activeTarget": "DevKit-E8@Other",
            "targetSet": {"Selected": {"activeTargetType": "DevKit-E8", "DevKit-E8": 1}},
        }))

    def flash_script(self, *args):
        return subprocess.run([sys.executable, str(ROOT / "scripts/create_model_flash.py"),
                               "--solution", str(self.solution_file), *map(str, args)],
                              text=True, capture_output=True)

    def prepare_ospi(self):
        self.network["flash_ospi"] = True
        self.network["ospi"] = {"address": 0xC0010000, "size": 0x10000}
        self.write_config()
        layer = self.project / "ai_layer"
        layer.mkdir()
        pte = layer / "model.pte"
        pte.write_bytes(b"fixture network payload")
        cache = self.project / self.network["safetensors"]
        cache.parent.mkdir(exist_ok=True)
        cache.write_bytes(b"fixture cache")
        (self.project / self.network["graph"]).write_bytes(b"fixture graph")
        report = {"project": "projects/another/another.cproject.yml", "config_sha256": sha256(self.config_file),
                  "pte_sha256": sha256(pte), **cache_provenance(self.project, self.network), "flash_ospi": True}
        (layer / "generation.json").write_text(json.dumps(report))
        runs = self.root / "application"
        runs.mkdir()
        (runs / "algorithm.FLM").write_bytes(b"fixture algorithm")
        self.run_file = runs / "application.cbuild-run.yml"
        self.run_file.write_text(yaml.safe_dump({"cbuild-run": {
            "output": [{"file": "application.axf", "type": "elf", "load": "image"}],
            "programming": [{"algorithm": "algorithm.FLM", "start": 0xC0000000, "size": 0x02000000}],
        }}))
        self.output = self.root / "result/model.cbuild-run.yml"

    def test_multiple_projects_require_selection(self):
        self.add_project("second")
        with self.assertRaisesRegex(ValueError, "exactly one"):
            selected_project(self.solution_file)

    def test_selection_requires_local_model_and_quantizer(self):
        self.network["model"] = "../../outside.py"
        self.write_config()
        with self.assertRaisesRegex(ValueError, "inside its project"):
            selected_project(self.solution_file)
        self.network["model"] = "model/model.py"
        self.network["quantize"] = "../../outside.py"
        self.write_config()
        with self.assertRaisesRegex(ValueError, "inside its project"):
            selected_project(self.solution_file)

    def test_selection_reads_and_validates_quantization_metadata(self):
        for provenance in ("full", "partial", "already", "synthetic"):
            with self.subTest(provenance=provenance):
                self.network["quantization"].update(quantization=provenance, error={
                    "recognition_percent": 96.1, "signed_delta": -0.4,
                    "confusion_matrix": [[92, 8], [5, 95]],
                    "future_metric": {"units": "custom", "values": [1, 2]},
                })
                self.write_config()
                self.assertEqual(selected_project(self.solution_file)[4]["quantization"],
                                 self.network["quantization"])
        for invalid in (None, {"type": "post_training_quantization"},
                        {"type": "post_training_quantization", "quantization": "fake", "error": None},
                        {"type": "unknown", "quantization": "synthetic", "error": {}}):
            with self.subTest(invalid=invalid):
                self.network["quantization"] = invalid
                self.write_config()
                with self.assertRaisesRegex(ValueError, r"network\.quantization"):
                    selected_project(self.solution_file)
        del self.network["quantization"]
        self.write_config()
        with self.assertRaisesRegex(ValueError, "quantization.*required"):
            selected_project(self.solution_file)

    def test_ui_selects_application_among_multiple_listed_projects(self):
        second = self.add_project("second")
        self.add_project("FlashLoader", application=False)
        self.select_contexts("second.Release", "FlashLoader.FlashLoader")
        # A stale generated build-set must not override the current UI choice.
        (self.root / "Selected.cbuild-set.yml").write_text(yaml.safe_dump({
            "cbuild-set": {"contexts": [{"context": "another.Debug+DevKit-E8"}]}}))
        result = selected_project(self.solution_file)
        self.assertEqual(result[2], second)
        self.assertEqual(result[4]["name"], "second")
        self.select_contexts("another.Debug")
        self.assertEqual(selected_project(self.solution_file)[2].parent, self.project)

    def test_unnamed_target_set_and_nested_solution_use_workspace_selection(self):
        self.add_project("second")
        self.select_contexts("another.Debug")
        self.solution["target-types"][0]["target-set"][1]["set"] = None
        nested = self.root / "nested"
        nested.mkdir()
        self.solution_file = nested / self.solution_file.name
        for entry in self.solution["projects"]:
            entry["project"] = "../" + entry["project"]
        self.write_config()
        settings = self.root / ".vscode/cmsis.json"
        settings.write_text(json.dumps({"targetSet": {
            "nested/Selected": {"activeTargetType": "DevKit-E8"}}}))
        self.assertEqual(selected_project(self.solution_file)[2].parent, self.project)

    def test_legacy_build_set_selects_project_without_ui_settings(self):
        second = self.add_project("second")
        (self.root / "Selected.cbuild-set.yml").write_text(yaml.safe_dump({
            "cbuild-set": {"contexts": [{"context": "second.Release+DevKit-E8"}]}}))
        self.assertEqual(selected_project(self.solution_file)[2], second)

    def test_ambiguous_or_empty_ui_selection_is_rejected(self):
        self.add_project("second")
        self.add_project("FlashLoader", application=False)
        for contexts in (("another.Debug", "second.Debug"), ("FlashLoader.FlashLoader",), ()):
            with self.subTest(contexts=contexts):
                self.select_contexts(*contexts)
                with self.assertRaisesRegex(ValueError, "exactly one application"):
                    selected_project(self.solution_file)

    def test_stale_ui_selection_is_rejected(self):
        self.select_contexts("removed.Debug")
        with self.assertRaisesRegex(ValueError, "not listed"):
            selected_project(self.solution_file)
        self.solution["target-types"] = []
        self.write_config()
        with self.assertRaisesRegex(ValueError, "selected target"):
            selected_project(self.solution_file)

    def test_explicit_project_overrides_ui_by_name_or_path(self):
        second = self.add_project("second")
        self.select_contexts("another.Debug")
        for selector in ("second", "projects/second/second.cproject.yml", second):
            with self.subTest(selector=selector):
                self.assertEqual(selected_project(self.solution_file, selector)[2], second)
        with self.assertRaisesRegex(ValueError, "--project"):
            selected_project(self.solution_file, "missing")

    def test_resolves_catalog_solution_by_project_or_active_solution(self):
        local_solution = demo_solution(self.project)
        self.solution["projects"] = [{"project": "another.cproject.yml"}]
        local_solution.write_text(yaml.safe_dump({"solution": self.solution}))
        settings = self.root / ".vscode/cmsis.json"
        settings.parent.mkdir()
        settings.write_text(json.dumps({"activeSolution": "../projects/another/another.csolution.yml"}))
        with patch("project_config.ROOT", self.root):
            for selector in (None, "another", "projects/another/another.cproject.yml",
                             self.project / "another.cproject.yml"):
                with self.subTest(selector=selector):
                    solution_file, _, project_file, _, _ = selected_project(project=selector)
                    self.assertEqual(solution_file, local_solution)
                    self.assertEqual(project_file, self.project / "another.cproject.yml")

    def test_flash_cli_uses_ui_or_explicit_project(self):
        self.add_project("second")
        self.select_contexts("second.Release")
        result = self.flash_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("second: flash_ospi is false", result.stdout)
        result = self.flash_script("--project", "another")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("AnotherNetwork: flash_ospi is false", result.stdout)

    def test_ai_generation_uses_selected_project_with_multiple_listed(self):
        second = self.add_project("second")
        self.select_model_inputs(second.parent)
        original_layer = self.project / "ai_layer"
        original_layer.mkdir()
        (original_layer / "model.pte").write_bytes(b"first project PTE")
        self.select_contexts("second.Release")
        (second.parent / self.network["safetensors"]).write_bytes(b"second cache")
        (second.parent / self.network["graph"]).write_bytes(b"second graph")
        with (patch.object(sys, "argv", ["create_ai_layer.py", "--solution", str(self.solution_file)]),
              patch.object(create_ai_layer, "executorch_pack", return_value=("1.4.1", self.root)),
              patch.object(create_ai_layer, "prepare_quantized_model"),
              patch.object(create_ai_layer, "compile_spec"),
              patch.object(create_ai_layer, "vela_provenance", return_value=self.network["vela"]),
              patch.object(create_ai_layer, "load_quantized_program"),
              patch.object(create_ai_layer, "export_model", return_value=(b"second PTE", 1)),
              patch.object(create_ai_layer, "components", return_value=(["Runtime"], []))):
            create_ai_layer.main()
        layer = second.parent / "ai_layer"
        self.assertFalse((self.root / "ai_layer").exists())
        self.assertEqual((layer / "model.pte").read_bytes(), b"second PTE")
        report = json.loads((layer / "generation.json").read_text())
        self.assertEqual(report["project"], "projects/second/second.cproject.yml")
        self.assertEqual(yaml.safe_load((layer / "ai_layer.clayer.yml").read_text())["layer"]["description"], "second")
        self.assertFalse((self.project / self.network["safetensors"]).exists())
        self.assertEqual((original_layer / "model.pte").read_bytes(), b"first project PTE")

    def test_existing_pte_skips_lowering_and_preserves_bindings_and_provenance(self):
        layer = self.project / "ai_layer"
        layer.mkdir()
        originals = {name: f"original {name}".encode() for name in (
            "model.pte", "model_pte.c", "model_pte.h", "ai_layer.clayer.yml", "generation.json")}
        for name, content in originals.items():
            (layer / name).write_bytes(content)
        original_config = self.config_file.read_bytes()
        with (patch.object(sys, "argv", ["create_ai_layer.py", "--solution", str(self.solution_file)]),
              patch.object(create_ai_layer, "compile_spec") as compile_spec,
              patch.object(create_ai_layer, "external_network") as external_network,
              patch.object(create_ai_layer, "export_model") as export_model):
            create_ai_layer.main()
        for mock in (compile_spec, external_network, export_model):
            mock.assert_not_called()
        self.assertEqual({name: (layer / name).read_bytes() for name in originals}, originals)
        self.assertEqual(self.config_file.read_bytes(), original_config)

    def test_variant_selection_records_the_active_model_inputs_and_configuration(self):
        self.select_model_inputs(self.project)
        original = self.solution_file.read_bytes()
        variant = {**self.network, "variant": "lower_accuracy", "graph": "model/alternate.pt2",
                   "safetensors": "model/alternate.safetensors"}
        variant_config = self.project / "model/alternate.yml"
        variant_config.write_text(yaml.safe_dump({"network": variant}))
        self.solution_file.write_bytes(model_inputs_record(self.solution_file, self.project, variant, variant_config))
        _, solution, _, selected_config, network = selected_project(self.solution_file)
        self.assertEqual(selected_config, variant_config)
        self.assertEqual(network, variant)
        self.assertEqual(solution["mlops"]["model"]["input"][0]["file"], "projects/another/model/alternate.pt2")
        base = model_inputs_record(self.solution_file, self.project, self.network, self.config_file)
        self.assertEqual(yaml.safe_load(base), yaml.safe_load(original))

    def test_mram_skips_programming_and_embeds_model(self):
        result = self.flash_script("--output", self.root / "unused.yml")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("flash_ospi is false", result.stdout)
        self.assertFalse((self.root / "unused.yml").exists())
        self.assertIn("0x01, 0x02", c_array(b"\x01\x02", self.network))
        self.assertNotIn("0xc0", c_array(b"\x01\x02", self.network))

    def test_model_header_supplies_exact_length_and_crc_for_ospi_readback(self):
        # Standard CRC-32/ISO-HDLC check vector, also used by the firmware.
        self.network["flash_ospi"] = True
        generated = header(self.network, b"123456789")
        self.assertIn("#define MODEL_PTE_SIZE_BYTES 9U", generated)
        self.assertIn("#define MODEL_PTE_CRC32 0xcbf43926U", generated)
        self.assertIn("extern const unsigned char *const model_pte;", generated)

    def test_ospi_uses_selected_model_address_and_preserves_relative_algorithm(self):
        self.prepare_ospi()
        # A legacy global layer must never be selected, even if it exists.
        legacy = self.root / "ai_layer"
        legacy.mkdir()
        (legacy / "model.pte").write_bytes(b"wrong global model")
        self.add_project("unselected")
        self.select_contexts("another.Release")
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertEqual(result.returncode, 0, result.stderr)
        run = yaml.safe_load(self.output.read_text())["cbuild-run"]
        self.assertEqual(len(run["output"]), 1)
        self.assertEqual(run["output"][0]["file"], (self.project / "ai_layer/model.pte").as_posix())
        self.assertEqual(run["output"][0]["load-offset"], 0xC0010000)
        self.assertIn("AnotherNetwork", run["output"][0]["info"])
        self.assertEqual(run["programming"][0]["algorithm"], (self.run_file.parent / "algorithm.FLM").as_posix())
        source = c_array(b"\x01\x02", self.network)
        self.assertIn("0xc0010000", source)
        self.assertNotIn("0x01, 0x02", source)

    def test_demo_solution_programs_a_layer_generated_with_the_root_solution(self):
        self.prepare_ospi()
        self.solution_file = demo_solution(self.project)
        self.solution["projects"] = [{"project": "another.cproject.yml"}]
        self.write_config()
        result = self.flash_script("--run", self.run_file)
        self.assertEqual(result.returncode, 0, result.stderr)
        run = self.root / "out/another-model.cbuild-run.yml"
        self.assertEqual(yaml.safe_load(run.read_text())["cbuild-run"]["solution"], self.solution_file.as_posix())

    def test_ospi_rejects_stale_model_and_too_small_partition(self):
        self.prepare_ospi()
        (self.project / "ai_layer/model.pte").write_bytes(b"changed payload")
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match", result.stderr)
        self.assertFalse(self.output.exists())
        self.network["ospi"]["size"] = 1
        with self.assertRaisesRegex(ValueError, "does not fit"):
            c_array(b"\x01\x02", self.network)

    def test_ospi_archived_pte_keeps_one_root_layer_and_flashes_matching_pair(self):
        self.prepare_ospi()
        layer = self.project / "ai_layer"
        self.network["pte"] = "ai_layer/fully_accurate/span_x3.pte"
        self.network["assets"] = {"sr2": {"file": "ai_layer/fully_accurate/span_x2.pte", "address": 0xC0010100}}
        primary = self.project / self.network["pte"]
        companion = self.project / self.network["assets"]["sr2"]["file"]
        companion.parent.mkdir()
        companion.write_bytes(b"companion PTE")
        self.select_model_inputs(self.project)
        with (patch.object(sys, "argv", ["create_ai_layer.py", "--solution", str(self.solution_file),
                                        "--project", "another"]),
              patch.object(create_ai_layer, "executorch_pack", return_value=("1.4.1", self.root)),
              patch.object(create_ai_layer, "prepare_quantized_model"),
              patch.object(create_ai_layer, "compile_spec"),
              patch.object(create_ai_layer, "vela_provenance", return_value=self.network["vela"]),
              patch.object(create_ai_layer, "load_quantized_program"),
              patch.object(create_ai_layer, "export_model", return_value=(b"selected PTE", 1)),
              patch.object(create_ai_layer, "components", return_value=(["Runtime"], []))):
            create_ai_layer.main()
        self.assertEqual(primary.read_bytes(), b"selected PTE")
        self.assertEqual((layer / "model.pte").read_bytes(), b"fixture network payload")
        source = layer / "model_pte.c"
        self.assertIn(f'Source PTE ({self.network["variant"]}): {self.network["pte"]}', source.read_text())
        self.assertTrue(primary.with_name("generation.json").is_file())

        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertEqual(result.returncode, 0, result.stderr)
        images = yaml.safe_load(self.output.read_text())["cbuild-run"]["output"]
        self.assertEqual([image["file"] for image in images], [primary.as_posix(), companion.as_posix()])
        source.write_text(source.read_text().replace("fully_accurate/span_x3.pte", "lower_accuracy/span_x3.pte"))
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("root AI layer selects a different PTE", result.stderr)

    def test_ospi_accepts_legacy_config_hash_when_only_baseline_variant_was_added(self):
        self.prepare_ospi()
        report_path = self.project / "ai_layer/generation.json"
        report = json.loads(report_path.read_text())
        del self.network["variant"]
        self.write_config()
        report["config_sha256"] = sha256(self.config_file)
        report_path.write_text(json.dumps(report))

        self.network["variant"] = "fully_accurate"
        self.write_config()
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertEqual(result.returncode, 0, result.stderr)

        self.network["variant"] = "fully_quantized"
        self.write_config()
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match", result.stderr)

    def test_ospi_explicit_algorithm_selects_matching_overlapping_range(self):
        self.prepare_ospi()
        loader = self.run_file.parent / "project.FLM"
        loader.write_bytes(b"project loader")
        run = yaml.safe_load(self.run_file.read_text())
        selected = {"algorithm": "project.FLM", "start": 0xC0000000,
                    "size": 0x04000000, "ram-start": 0, "ram-size": 0x40000}
        run["cbuild-run"]["programming"].append(selected)
        self.run_file.write_text(yaml.safe_dump(run))
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Expected one programming algorithm", result.stderr)
        result = self.flash_script("--run", self.run_file, "--output", self.output,
                                   "--algorithm", loader)
        self.assertEqual(result.returncode, 0, result.stderr)
        programmed = yaml.safe_load(self.output.read_text())["cbuild-run"]
        self.assertEqual(programmed["programming"], [{**selected, "algorithm": loader.as_posix()}])

    def test_ospi_assets_are_bounded_hashed_and_programmed(self):
        self.prepare_ospi()
        base = self.network["ospi"]["address"]
        self.network["assets"] = {
            "prefix": {"file": "model/prefix.bin", "address": base + 0x1000},
            "bos": {"file": "model/bos.bin", "address": base + 0x2000},
        }
        for asset in self.network["assets"].values():
            (self.project / asset["file"]).write_bytes(b"123456789")
        self.write_config()
        assets = model_assets(self.project, self.network, 23)
        generated = header(self.network, b"pte", assets)
        self.assertIn("#define MODEL_ASSET_PREFIX_SIZE_BYTES 9U", generated)
        self.assertIn("#define MODEL_ASSET_PREFIX_CRC32 0xcbf43926U", generated)
        report_path = self.project / "ai_layer/generation.json"
        report = json.loads(report_path.read_text())
        report.update(config_sha256=sha256(self.config_file), assets=assets)
        report_path.write_text(json.dumps(report))
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertEqual(result.returncode, 0, result.stderr)
        run = yaml.safe_load(self.output.read_text())["cbuild-run"]
        self.assertEqual(run["output"][0]["load-offset"], base)
        self.assertEqual({item["load-offset"] for item in run["output"][1:]},
                         {base + 0x1000, base + 0x2000})
        (self.project / "model/bos.bin").write_bytes(b"changed")
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match", result.stderr)

    def test_ospi_rejects_changed_single_graph_with_unchanged_weights(self):
        self.prepare_ospi()
        (self.project / self.network["graph"]).write_bytes(b"changed operator graph")
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match", result.stderr)
        self.assertFalse(self.output.exists())

    def test_ospi_assets_reject_overlap_out_of_bounds_and_external_paths(self):
        self.prepare_ospi()
        base = self.network["ospi"]["address"]
        (self.project / "model/asset.bin").write_bytes(b"asset")
        self.network["assets"] = {"prefix": {"file": "model/asset.bin", "address": base}}
        with self.assertRaisesRegex(ValueError, "overlaps PTE"):
            model_assets(self.project, self.network, 23)
        self.network["assets"]["prefix"]["address"] = base + self.network["ospi"]["size"] - 1
        with self.assertRaisesRegex(ValueError, "exceeds"):
            model_assets(self.project, self.network, 23)
        self.network["assets"]["prefix"]["address"] = base + 0x1000
        self.network["assets"]["bos"] = dict(self.network["assets"]["prefix"])
        with self.assertRaisesRegex(ValueError, "overlaps prefix"):
            model_assets(self.project, self.network, 23)
        del self.network["assets"]["bos"]
        self.network["assets"]["prefix"]["file"] = "../../outside.bin"
        with self.assertRaisesRegex(ValueError, "inside model"):
            model_assets(self.project, self.network, 23)

    def test_named_methods_validate_paths_and_bind_all_flash_caches(self):
        self.prepare_ospi()
        del self.network["graph"]
        del self.network["safetensors"]
        self.network["methods"] = {
            name: {"graph": f"model/{name}.pt2", "safetensors": f"model/{name}.safetensors",
                   "delegate": name != "text_embedding"}
            for name in ("backbone", "synthesize", "text_embedding")
        }
        for name, method in self.network["methods"].items():
            for key in ("graph", "safetensors"):
                (self.project / method[key]).write_bytes(f"{name} {key}".encode())
        self.write_config()
        self.assertEqual(selected_project(self.solution_file)[4]["methods"], self.network["methods"])
        report_path = self.project / "ai_layer/generation.json"
        report = json.loads(report_path.read_text())
        report.pop("safetensors_sha256")
        report.update(cache_provenance(self.project, self.network))
        report["config_sha256"] = sha256(self.config_file)
        report_path.write_text(json.dumps(report))
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertEqual(result.returncode, 0, result.stderr)
        (self.project / self.network["methods"]["text_embedding"]["safetensors"]).write_bytes(b"changed CPU lookup")
        result = self.flash_script("--run", self.run_file, "--output", self.output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match", result.stderr)
        self.network["methods"]["text_embedding"]["graph"] = "../../outside.pt2"
        self.write_config()
        with self.assertRaisesRegex(ValueError, "inside its project"):
            selected_project(self.solution_file)

    def test_entry_point_calls_selected_quantizer_on_first_run_and_force(self):
        script = self.project / self.network["quantize"]
        script.write_text('''import argparse
from pathlib import Path
parser = argparse.ArgumentParser()
parser.add_argument("--solution", required=True)
parser.add_argument("--project", required=True)
args = parser.parse_args()
project = Path(args.project).resolve().parent
marker = project / "calls.txt"
with marker.open("a") as calls:
    calls.write(str(Path(args.solution).resolve()) + "|" + str(Path(args.project).resolve()) + "\\n")
cache = project / "model/model_quantized.safetensors"
cache.parent.mkdir(exist_ok=True)
cache.write_bytes(b"project-owned quantization")
cache.with_suffix(".pt2").write_bytes(b"quantized graph")
''')
        marker = self.project / "calls.txt"
        project_file = self.project / "another.cproject.yml"
        # The child must receive the resolved project, even if UI selection changes.
        self.add_project("second")
        self.select_contexts("second.Release")
        prepare_quantized_model(self.solution_file, project_file, self.network)
        self.assertEqual(marker.read_text().splitlines(), [f"{self.solution_file}|{project_file}"])
        prepare_quantized_model(self.solution_file, project_file, self.network)
        self.assertEqual(len(marker.read_text().splitlines()), 1)
        prepare_quantized_model(self.solution_file, project_file, self.network, force=True)
        self.assertEqual(len(marker.read_text().splitlines()), 2)

    def test_external_mlops_input_and_vela_record(self):
        self.solution["mlops"]["model"] = {"input": [{
            "name": "forward", "file": "projects/another/model/imported.pt2",
        }]}
        self.write_config()
        (self.project / "model/imported.pt2").touch()
        with self.config_file.open("a") as stream:
            stream.write("# Keep this project note.\n")
        network = create_ai_layer.external_network(self.solution_file, self.solution, self.project, self.network)
        self.assertEqual(network["graph"], "model/imported.pt2")
        self.assertNotIn("safetensors", network)
        vela = {**self.network["vela"], "system_config": "New_System"}
        config = create_ai_layer.network_record(self.config_file, network, vela).decode()
        self.assertIn("# Keep this project note.", config)
        self.assertEqual(yaml.safe_load(config)["network"], {**network, "vela": vela})
        self.solution["mlops"]["model"]["input"][0]["file"] = "different.pt2"
        with self.assertRaisesRegex(ValueError, "Stale model inputs"):
            create_ai_layer.external_network(self.solution_file, self.solution, self.project, self.network)

    def test_compile_spec_uses_the_ini_resolved_by_cmsis_without_an_override(self):
        self.solution["mlops"]["vela"].pop("ini")
        self.write_config()
        ini = self.root / ".cmsis/ensemble_vela.ini"
        ini.parent.mkdir()
        ini.write_bytes((ROOT / ".cmsis/ensemble_vela.ini").read_bytes())
        spec = compile_spec(self.solution_file)
        self.assertIn(f"--config={ini.resolve()}", spec.compiler_flags)

    def test_project_quantization_and_cache_reuse_leave_test_data_untouched(self):
        import torch
        from safetensors.torch import load_file
        script = ROOT / "projects/template_mram/model/quantize.py"
        module_spec = importlib.util.spec_from_file_location("template_quantizer", script)
        quantizer = importlib.util.module_from_spec(module_spec)
        module_spec.loader.exec_module(quantizer)
        (self.project / self.network["quantize"]).write_bytes(script.read_bytes())
        test_header = self.project / "model/model_test_data.h"
        fixed_header = (ROOT / "projects/template_mram/model/model_test_data.h").read_bytes()
        test_header.write_bytes(fixed_header)
        model_dir = self.project / "model"
        model_dir.mkdir(exist_ok=True)
        source = model_dir / "model.py"
        original = (ROOT / "projects/template_mram/model/model.py").read_text()
        source.write_text(original)
        spec = compile_spec(self.solution_file)
        quantizer.quantize_model(spec, self.project, self.network)
        program = load_quantized_program(spec.target, self.project, self.network)
        sample = quantizer.calibration_inputs()[0]
        with torch.no_grad():
            expected = program.module()(sample)
        weights = self.project / self.network["safetensors"]
        first_hash = sha256(weights)
        tensors = {key: value.clone() for key, value in load_file(weights).items()}
        self.assertTrue(any(t.dtype == torch.int16 for t in tensors.values()))
        self.assertFalse(any(t.dtype == torch.int8 for t in tensors.values()))
        quantizers = [node for node in program.graph.nodes
                      if node.target == torch.ops.quantized_decomposed.quantize_per_tensor.default]
        self.assertTrue(quantizers)
        self.assertTrue(all(node.args[-1] == torch.int16 for node in quantizers))
        self.assertTrue(any(node.target == torch.ops.aten.mul.Tensor for node in program.graph.nodes))
        self.assertFalse(any('conv' in str(node.target) for node in program.graph.nodes))
        torch.testing.assert_close(expected, 2.0*sample, atol=0.0001, rtol=0)
        self.assertFalse(any(key.startswith("test.") for key in tensors))
        source.write_text("raise RuntimeError('original network was imported')\n")
        program = load_quantized_program(spec.target, self.project, self.network)
        with torch.no_grad():
            torch.testing.assert_close(program.module()(sample), expected)
        self.assertEqual(sha256(weights), first_hash)
        with self.assertRaisesRegex(RuntimeError, "original network was imported"):
            quantizer.quantize_model(spec, self.project, self.network)
        source.write_text(original.replace("GAIN = 2.0", "GAIN = 1.5"))
        quantizer.quantize_model(spec, self.project, self.network)
        regenerated = load_quantized_program(spec.target, self.project, self.network)
        with torch.no_grad():
            self.assertFalse(torch.equal(regenerated.module()(sample), expected))
        self.assertNotEqual(sha256(weights), first_hash)
        self.assertEqual(test_header.read_bytes(), fixed_header)


if __name__ == "__main__":
    unittest.main()
