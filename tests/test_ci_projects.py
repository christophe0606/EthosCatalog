# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Exercise CI selection, project validation, failure reports and build isolation."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import yaml

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import ci_projects as ci
from project_config import demo_solution


class CIProjects(unittest.TestCase):
    def setUp(self):
        (ROOT / "tmp").mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=ROOT / "tmp")
        self.root = Path(self.temp.name)
        self.addCleanup(self.temp.cleanup)
        self.report = ci.Report(self.root / "reports")
        self.configs = {}

    def write_solution(self, name):
        path = demo_solution(self.root / "projects" / name)
        path.write_text(yaml.safe_dump({"solution": self.configs[name]}))

    def project(self, name="demo"):
        directory = self.root / "projects" / name
        for folder in ci.DIRECTORIES:
            (directory / folder).mkdir(parents=True, exist_ok=True)
        for file in ci.STREAM_FILES:
            (directory / file).parent.mkdir(parents=True, exist_ok=True)
            (directory / file).write_text("// fixture\n")
        (directory / "README.md").write_text("---\ncategory: audio\ndescription: A demo.\n---\n")
        (directory / "app.py").write_text("from cmsis_stream.cg.scheduler import Graph\n")
        (directory / "linker.sct.src").write_text("/* fixture */\n")
        (directory / "model/graph.pt2").write_bytes(b"graph")
        (directory / "model/weights.safetensors").write_bytes(b"weights")
        network = yaml.safe_load((ROOT / "projects/template_mram/model/network.yml").read_text())
        network["network"]["graph"] = "model/graph.pt2"
        network["network"]["safetensors"] = "model/weights.safetensors"
        (directory / "model/network.yml").write_text(yaml.safe_dump(network))
        cproject = directory / f"{name}.cproject.yml"
        cproject.write_text("project:\n  linker:\n  - script: linker.sct.src\n")
        self.configs[name] = {
            "packs": [{"pack": "PyTorch::ExecuTorch@1.4.1"}],
            "projects": [{"project": cproject.name}],
            "target-types": [{"type": "Board", "target-set": [
                {"set": "Release", "images": [{"project-context": f"{name}.Release"}]},
            ]}],
        }
        self.write_solution(name)
        return directory

    def errors(self):
        return "\n".join(error for item in self.report.data["checks"] for error in item["errors"])

    def test_select_only_changed_project_and_ignore_deleted_project(self):
        self.project("first")
        self.project("second")
        paths = ["projects/first/README.md", "projects/deleted/app.py", "documentation/HOWTO.md"]
        self.assertEqual(ci.affected_projects(self.root, paths), ["first"])
        self.assertEqual(ci.affected_projects(self.root, ["README.md"]), [])

    def test_shared_changes_and_manual_run_include_each_project(self):
        self.project("first")
        self.project("second")
        for paths in (None, ["common/node.hpp"], ["schema/network.schema.yml"], ["setup_venv.py"]):
            self.assertEqual(ci.affected_projects(self.root, paths), ["first", "second"])

    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.root, text=True).strip()

    def init_git(self):
        self.git("init", "--initial-branch=main")
        self.git("config", "user.email", "ci@example.invalid")
        self.git("config", "user.name", "CI test")
        self.git("add", "projects")
        self.git("commit", "-qm", "Initial")
        return self.git("rev-parse", "HEAD")

    def select_event(self, event, payload):
        path = self.root / "event.json"
        path.write_text(json.dumps(payload))
        with patch.dict(os.environ, {"GITHUB_EVENT_NAME": event, "GITHUB_EVENT_PATH": str(path),
                                     "GITHUB_OUTPUT": str(self.root / "output")}):
            ci.select(self.root, self.report)
        return self.report.data["projects"]

    def test_push_includes_every_commit_and_both_sides_of_move(self):
        first = self.project("first")
        second = self.project("second")
        before = self.init_git()
        (first / "README.md").write_text("changed")
        self.git("add", ".")
        self.git("commit", "-qm", "First change")
        self.git("mv", str(first / "app.py"), str(second / "moved.py"))
        self.git("commit", "-qm", "Move between projects")
        self.assertEqual(self.select_event("push", {"before": before}), ["first", "second"])

    def test_pr_uses_merge_base_without_unrelated_base_changes(self):
        first = self.project("first")
        second = self.project("second")
        self.init_git()
        self.git("checkout", "-qb", "feature")
        (first / "README.md").write_text("feature change")
        self.git("add", ".")
        self.git("commit", "-qm", "Feature")
        self.git("checkout", "-q", "main")
        (second / "README.md").write_text("base change")
        self.git("add", ".")
        self.git("commit", "-qm", "Advance base")
        base = self.git("rev-parse", "HEAD")
        self.git("checkout", "-q", "feature")
        self.assertEqual(self.select_event("pull_request", {"pull_request": {"base": {"sha": base}}}), ["first"])

    def test_initial_push_selects_all(self):
        self.project()
        self.assertEqual(self.select_event("push", {"before": "0" * 40}), ["demo"])

    def test_unavailable_old_commit_conservatively_checks_each_project(self):
        self.project("first")
        self.project("second")
        with patch.object(ci, "git", side_effect=subprocess.CalledProcessError(128, "git")):
            self.assertEqual(self.select_event("push", {"before": "a" * 40}), ["first", "second"])

    def test_valid_project_without_optional_benchmark(self):
        self.project()
        ci.check_project(self.root, "demo", self.report)
        self.assertEqual(self.errors(), "")

    def metadata_only(self, directory):
        (directory / "README.md").write_text(
            "---\ncategory: speech\ndescription: Experimental port.\ncatalog: false\n"
            "ci:\n  mode: metadata_only\n  reason: Hardware feasibility failed; see CHECKPOINT.md.\n---\n")
        (directory / "CHECKPOINT.md").write_text("Unaccepted hardware results and reproduction instructions.\n")

    def test_metadata_only_retains_validation_and_explicitly_skips_binaries(self):
        directory = self.project()
        self.metadata_only(directory)
        (directory / "model/graph.pt2").unlink()
        (directory / "model/weights.safetensors").unlink()
        for path in (directory / "generated").iterdir():
            path.unlink()
        (directory / "generated").rmdir()
        ci.check_project(self.root, "demo", self.report)
        self.assertEqual(self.errors(), "")
        self.assertTrue(any(c.get("skipped") for c in self.report.data["checks"]))
        (directory / "linker.sct.src").unlink()
        ci.check_project(self.root, "demo", self.report)
        self.assertIn("linker.sct.src", self.errors())
        self.assertIn("SKIP", self.report.markdown()[0].read_text())

    def test_metadata_only_requires_checkpoint_and_valid_reason(self):
        directory = self.project()
        self.metadata_only(directory)
        readme = directory / "README.md"
        original = readme.read_text()
        for invalid in (original.replace("mode: metadata_only", "mode: disabled"),
                        original.replace("reason: Hardware feasibility failed; see CHECKPOINT.md.", "reason: ''")):
            readme.write_text(invalid)
            with self.assertRaises(ValueError):
                ci.build_exclusion(self.root, "demo")
        readme.write_text(original.replace("catalog: false", "catalog: true"))
        self.assertEqual(ci.build_exclusion(self.root, "demo"),
                         "Hardware feasibility failed; see CHECKPOINT.md.")
        (directory / "CHECKPOINT.md").unlink()
        with self.assertRaisesRegex(ValueError, "CHECKPOINT"):
            ci.build_exclusion(self.root, "demo")

    def test_catalog_false_alone_still_builds_and_metadata_only_runs_no_commands(self):
        directory = self.project()
        readme = directory / "README.md"
        readme.write_text(readme.read_text().replace("category: audio", "catalog: false\ncategory: audio"))
        self.assertIsNone(ci.build_exclusion(self.root, "demo"))
        self.metadata_only(directory)
        with patch.object(ci, "command") as command:
            ci.build(self.root, ["demo"], self.report)
        command.assert_not_called()
        self.assertTrue(self.report.data["checks"][-1].get("skipped"))

    def test_standalone_precompiled_validates_both_graphs_and_skips_pre_vela_and_build(self):
        directory = self.project()
        (directory / "README.md").write_text(
            "---\ncategory: vision\ndescription: Standalone demo.\ncatalog: false\n"
            "ci:\n  mode: standalone_precompiled\n  reason: Model is prepared locally.\n---\n")
        for file in (directory / "model").iterdir():
            file.unlink()
        for mode in ("playback", "recorder"):
            (directory / "generated" / mode).mkdir()
        generated = directory / "generated"
        for file in generated.iterdir():
            if file.is_file():
                (generated / "playback" / file.name).write_bytes(file.read_bytes())
                file.rename(generated / "recorder" / file.name)
        cproject = directory / "demo.cproject.yml"
        cproject.write_text(cproject.read_text() +
            "  groups:\n  - group: Graphs\n    files:\n"
            "    - file: generated/playback/scheduler_app.cpp\n"
            "    - file: generated/recorder/scheduler_app.cpp\n")

        ci.check_project(self.root, "demo", self.report)
        self.assertEqual(self.errors(), "")
        skips = [check for check in self.report.data["checks"] if check.get("skipped")]
        self.assertEqual([check["check"] for check in skips],
                         ["Pre-Vela network configuration, weights and assets"])
        with patch.object(ci, "command") as command:
            ci.build(self.root, ["demo"], self.report)
        command.assert_not_called()
        self.assertEqual(self.report.data["checks"][-1]["skipped"], "Model is prepared locally.")

        (generated / "recorder" / "app_sizes.h").unlink()
        (directory / "model/benchmark.yml").write_text("benchmarks: {}\n")
        ci.check_project(self.root, "demo", self.report)
        self.assertIn("generated/recorder/app_sizes.h", self.errors())
        self.assertIn("$.benchmarks", self.errors())

    def test_standalone_precompiled_requires_explicit_catalog_exclusion(self):
        directory = self.project()
        (directory / "README.md").write_text(
            "---\ncategory: vision\ndescription: Standalone demo.\n"
            "ci:\n  mode: standalone_precompiled\n  reason: Model is prepared locally.\n---\n")
        with self.assertRaisesRegex(ValueError, "catalog: false"):
            ci.build_exclusion(self.root, "demo")

    def test_reports_independent_validation_errors_together(self):
        directory = self.project()
        (directory / "nodes").rmdir()
        (directory / "RTE/CMSIS/stream_init.cpp").unlink()
        (directory / "hardware_params.h").unlink()
        (directory / "README.md").write_text("# No YAML header\n")
        (directory / "app.py").write_text('# import cmsis_stream\nx = "import cmsis_stream"\n')
        (directory / "model/graph.pt2").unlink()
        (directory / "model/weights.safetensors").unlink()
        (directory / "model/benchmark.yml").write_text("benchmarks: {}\n")
        (directory / "linker.sct.src").unlink()
        ci.check_project(self.root, "demo", self.report)
        errors = self.errors()
        for text in ("nodes/", "RTE/CMSIS/stream_init.cpp", "hardware_params.h", "YAML header", "import cmsis_stream",
                     "graph.pt2", "weights.safetensors", "$.benchmarks", "linker.sct.src"):
            self.assertIn(text, errors)
        output, failed = self.report.markdown()
        self.assertTrue(failed)
        self.assertIn("## Errors", output.read_text())
        self.assertIn("graph.pt2", ci.Report(self.report.directory).markdown()[0].read_text())

    def test_cache_must_be_the_configured_file_inside_model(self):
        directory = self.project()
        (directory / "outside.pt2").write_bytes(b"graph")
        path = directory / "model/network.yml"
        doc = yaml.safe_load(path.read_text())
        doc["network"]["graph"] = "outside.pt2"
        path.write_text(yaml.safe_dump(doc))
        ci.check_project(self.root, "demo", self.report)
        self.assertIn("inside model/", self.errors())

    def test_duplicate_yaml_keys_and_invalid_network_schema_fail(self):
        directory = self.project()
        (directory / "README.md").write_text("---\ncategory: a\ncategory: b\ndescription: demo\n---\n")
        (directory / "model/network.yml").write_text("network:\n  flash_ospi: wrong\n")
        ci.check_project(self.root, "demo", self.report)
        self.assertIn("duplicate key", self.errors())
        self.assertIn("is not of type 'boolean'", self.errors())

    def test_ci_rejects_invalid_quantization_provenance(self):
        directory = self.project()
        path = directory / "model/network.yml"
        document = yaml.safe_load(path.read_text())
        document["network"]["quantization"]["quantization"] = "fake"
        path.write_text(yaml.safe_dump(document))
        ci.check_project(self.root, "demo", self.report)
        self.assertIn("$.network.quantization.quantization", self.errors())

    def test_reject_target_set_selecting_multiple_projects(self):
        directory = self.project()
        config = self.configs["demo"]
        config["target-types"][0]["target-set"][0]["images"].append({"project-context": "other.Release"})
        with self.assertRaisesRegex(ValueError, "must select only demo"):
            ci.build_targets(config, directory / "demo.cproject.yml")

    def test_build_is_sequential_and_forces_clang_for_one_project_at_a_time(self):
        self.project("first")
        self.project("second")
        calls = []

        def record(root, report, project, label, args):
            calls.append((project, label, list(map(str, args))))
            return True

        with patch.object(ci, "command", side_effect=record):
            ci.build(self.root, ["first", "second"], self.report)
        self.assertEqual([(p, label) for p, label, _ in calls], [
            ("Environment", "CMSIS-Toolbox version"),
            ("Environment", "Build environment"),
            ("Environment", "Compiler toolchains"),
            ("first", "ExecuTorch runtime pack"),
            ("first", "Generate CMSIS Stream graph"), ("first", "Generate CMSIS MLOps"),
            ("first", "Generate project AI layer"),
            ("first", "LLVM build: Board@Release"),
            ("second", "Generate CMSIS Stream graph"), ("second", "Generate CMSIS MLOps"),
            ("second", "Generate project AI layer"),
            ("second", "LLVM build: Board@Release"),
        ])
        for project, label, args in calls:
            if label.startswith("LLVM build:"):
                self.assertEqual(Path(args[1]), Path("projects") / project / f"{project}.csolution.yml")
                self.assertEqual(args[-3:], ["--toolchain", "CLANG", "--packs"])
                self.assertIn("--active", args)

    def test_failed_layer_skips_its_build_and_next_project_gets_own_layer(self):
        self.project("first")
        self.project("second")
        calls = []

        def run(root, report, project, label, args):
            calls.append((project, label))
            return (project, label) != ("first", "Generate project AI layer")

        with patch.object(ci, "command", side_effect=run):
            ci.build(self.root, ["first", "second"], self.report)
        self.assertNotIn(("first", "LLVM build: Board@Release"), calls)
        self.assertEqual(calls[-2:], [("second", "Generate project AI layer"),
                                     ("second", "LLVM build: Board@Release")])

    def test_build_failure_does_not_prevent_remaining_targets_or_projects(self):
        self.project("first")
        self.project("second")
        self.configs["first"]["target-types"][0]["target-set"].insert(1, {
            "set": "Debug", "images": [{"project-context": "first.Debug"}],
        })
        self.write_solution("first")
        calls = []

        def run(root, report, project, label, args):
            calls.append((project, label))
            return (project, label) != ("first", "LLVM build: Board@Release")

        with patch.object(ci, "command", side_effect=run):
            ci.build(self.root, ["first", "second"], self.report)
        self.assertIn(("first", "LLVM build: Board@Debug"), calls)
        self.assertEqual(calls[-2:], [("second", "Generate project AI layer"),
                                     ("second", "LLVM build: Board@Release")])

    def test_failed_command_report_embeds_actual_diagnostics(self):
        ok = ci.command(self.root, self.report, "demo", "compile", [
            sys.executable, "-c", "import sys; print('error: undefined symbol'); sys.exit(2)",
        ])
        self.assertFalse(ok)
        output, failed = self.report.markdown()
        self.assertTrue(failed)
        self.assertIn("error: undefined symbol", output.read_text())
        self.assertIn("status 2", output.read_text())

    def test_missing_tool_reports_failure(self):
        self.assertFalse(ci.command(self.root, self.report, "demo", "compile", ["nonexistent-ci-tool"]))

    def test_setup_failures_fail_final_report_even_when_build_skipped(self):
        self.report.data["projects"] = ["demo"]
        self.report.save()
        steps = {"vcpkg": {"outcome": "failure"}, "build": {"outcome": "skipped"}}
        with patch.dict(os.environ, {"CI_STEPS": json.dumps(steps), "GITHUB_STEP_SUMMARY": str(self.root / "summary")}):
            self.assertEqual(ci.finish(self.report), 1)
        self.assertIn("vcpkg", self.errors())
        self.assertIn("Builds were skipped", self.errors())
        self.assertIn("**FAIL**", (self.root / "summary").read_text())

    def test_setup_failure_report_embeds_captured_output_when_available(self):
        for step, filename in (("system", "system-setup.log"),
                               ("executorch", "python-setup.log")):
            with self.subTest(step=step):
                report = ci.Report(self.root / step)
                diagnostic = "E: Failed to fetch package: 503 Service Unavailable"
                (report.directory / filename).write_text(diagnostic + "\n", encoding="utf-8")
                with patch.dict(os.environ, {"CI_STEPS": json.dumps({step: {"outcome": "failure"}})}):
                    self.assertEqual(ci.finish(report), 1)
                self.assertEqual(report.data["checks"][-1]["log"], filename)
                text = (report.directory / "validation-errors.md").read_text(encoding="utf-8")
                self.assertIn(diagnostic, text)
                self.assertIn(f"[{filename}]({filename})", text)

    def test_setup_failure_without_captured_output_still_reports_failure(self):
        with patch.dict(os.environ, {"CI_STEPS": json.dumps({"system": {"outcome": "failure"}})}):
            self.assertEqual(ci.finish(self.report), 1)
        self.assertIsNone(self.report.data["checks"][-1]["log"])
        self.assertIn("Actions job log", self.errors())

    def test_documentation_only_change_passes_with_no_build(self):
        with patch.dict(os.environ, {"CI_STEPS": json.dumps({"build": {"outcome": "skipped"}})}):
            self.assertEqual(ci.finish(self.report), 0)

    def test_error_report_works_when_python_dependencies_could_not_be_installed(self):
        # -S disables site-packages: reporting must use the standard library only.
        result = subprocess.run([
            sys.executable, "-S", str(ROOT / "scripts/ci_projects.py"), "report",
            "--report-dir", str(self.report.directory),
        ], capture_output=True, text=True, env=dict(
            os.environ, CI_STEPS=json.dumps({"executorch": {"outcome": "failure"}}),
            GITHUB_STEP_SUMMARY=str(self.root / "summary"),
        ))
        self.assertEqual(result.returncode, 1, result.stderr)
        text = (self.report.directory / "validation-errors.md").read_text()
        self.assertIn("**FAIL**", text)
        self.assertIn("executorch", text)


if __name__ == "__main__":
    unittest.main()
