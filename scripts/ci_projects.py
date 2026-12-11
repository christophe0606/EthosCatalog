#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Select, validate and sequentially build changed catalog projects in CI."""
from __future__ import annotations

import argparse
import ast
import json
import os
from pathlib import Path, PurePosixPath
import re
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SHARED_DIRS = {"common", "board", "thirdparty", "scripts", "schema", ".github", ".cmsis"}
SHARED_FILES = {"vcpkg-configuration.json", ".gitmodules", "AGENTS.md"}
DIRECTORIES = ("generated", "model", "nodes", "nodes_impl", "RTE")
STREAM_FILES = (
    "hardware_params.h",
    "stream_types.h", "datatypes.h", "RTE/CMSIS/app_config.hpp",
    "RTE/CMSIS/stream_init.cpp", "RTE/CMSIS/stream_init.hpp",
    "RTE/CMSIS/stream_runtime_config.hpp", "generated/scheduler_app.cpp",
    "generated/scheduler_app.h", "generated/AppNodes.hpp", "generated/app_params.c",
    "generated/app_params.h", "generated/app_sizes.h", "generated/stream_settings.h",
)


class Report:
    """Persist results after each check, including when a later command crashes."""

    def __init__(self, directory):
        self.directory = Path(directory)
        self.directory.mkdir(parents=True, exist_ok=True)
        self.path = self.directory / "results.json"
        self.data = json.loads(self.path.read_text()) if self.path.exists() else {
            "projects": [], "checks": [],
        }

    def save(self):
        self.path.write_text(json.dumps(self.data, indent=2) + "\n", encoding="utf-8")

    def add(self, project, check, errors=(), log=None, skipped=None):
        errors = list(errors)
        self.data["checks"].append({
            "project": project, "check": check, "errors": errors, "log": log,
            **({"skipped": skipped} if skipped else {}),
        })
        self.save()
        status = "FAIL" if errors else "SKIP" if skipped else "PASS"
        print(f"{status} {project}: {check}" + (f" ({skipped})" if skipped else ""), flush=True)
        for error in errors:
            print(f"  {error}", flush=True)
        return not errors

    def markdown(self):
        failures = [item for item in self.data["checks"] if item["errors"]]
        rows = ["# Project validation", "", f"Result: **{'FAIL' if failures else 'PASS'}**", "",
                "Projects: " + (", ".join(self.data["projects"]) or "none affected"), ""]
        if failures:
            rows += ["## Errors", ""]
            for item in failures:
                rows += [f"### {item['project']}: {item['check']}", ""]
                # Indented blocks keep arbitrary diagnostics literal in Markdown.
                for error in item["errors"]:
                    rows += ["    " + line for line in str(error).splitlines()]
                    rows.append("")
                if item["log"]:
                    rows += [f"Full output: [{item['log']}]({item['log']})", ""]
                    log = self.directory / item["log"]
                    if log.is_file():
                        rows += ["<details><summary>Command output</summary>", ""]
                        rows += ["    " + line for line in log.read_text(encoding="utf-8").splitlines()]
                        rows += ["", "</details>", ""]
        rows += ["## Checks", ""]
        for item in self.data["checks"]:
            status = "FAIL" if item["errors"] else "SKIP" if item.get("skipped") else "PASS"
            reason = f" — {item['skipped']}" if item.get("skipped") else ""
            rows.append(f"- {status}: {item['project']} / {item['check']}{reason}")
        output = self.directory / "validation-errors.md"
        output.write_text("\n".join(rows) + "\n", encoding="utf-8")
        return output, bool(failures)


def affected_projects(root, paths=None):
    available = {p.name for p in (root / "projects").iterdir()
                 if p.is_dir() and not p.name.startswith((".", "__"))}
    if paths is None:
        return sorted(available)
    selected = set()
    for path in paths:
        parts = PurePosixPath(path).parts
        if not parts:
            continue
        if parts[0] in SHARED_DIRS or path in SHARED_FILES or (
            len(parts) == 1 and path.startswith(("requirements", "setup_venv"))
        ):
            return sorted(available)
        if len(parts) >= 2 and parts[0] == "projects" and parts[1] in available:
            selected.add(parts[1])
    return sorted(selected)


def git(root, *args):
    return subprocess.check_output(["git", *args], cwd=root).decode("utf-8")


def select(root, report):
    event = os.environ.get("GITHUB_EVENT_NAME", "workflow_dispatch")
    paths = None
    if event in {"push", "pull_request"}:
        payload = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))
        base = payload["pull_request"]["base"]["sha"] if event == "pull_request" else payload["before"]
        if base and set(base) != {"0"}:
            if not re.fullmatch(r"[0-9a-fA-F]{40,64}", base):
                raise ValueError("Invalid base commit SHA")
            try:
                if event == "pull_request":
                    base = git(root, "merge-base", base, "HEAD").strip()
                # No rename detection: both sides of a cross-project move are checked.
                paths = git(root, "diff", "--name-only", "--no-renames", "-z", base, "HEAD").split("\0")
            except subprocess.CalledProcessError:
                # A force push can remove the old commit from fetched history.
                # Conservatively check every current project, still one at a time.
                print("Base comparison unavailable; checking each current project")
    projects = affected_projects(root, paths)
    report.data["projects"] = projects
    report.save()
    if output := os.environ.get("GITHUB_OUTPUT"):
        with Path(output).open("a", encoding="utf-8") as stream:
            stream.write(f"projects={json.dumps(projects)}\n")
            stream.write(f"has_projects={'true' if projects else 'false'}\n")
    print("Affected projects: " + (", ".join(projects) or "none"))


def solution(path):
    from validate_networks import load_yaml
    return load_yaml(path)["solution"]


def project_file(solution_path, config):
    directory = solution_path.parent.resolve()
    matches = [(directory / item["project"]).resolve() for item in config["projects"]]
    if len(matches) != 1 or matches[0].parent != directory or not matches[0].is_file():
        raise ValueError(f"{solution_path.name} must list exactly one cproject beside it")
    return matches[0]


def build_targets(config, cproject):
    """Use explicit target sets, never a solution-wide or wildcard build."""
    name = cproject.name.removesuffix(".cproject.yml").removesuffix(".cproject.yaml")
    targets = []
    for target in config.get("target-types", []):
        for selection in target.get("target-set", []):
            images = selection.get("images", [])
            projects = {image["project-context"].split(".", 1)[0]
                        for image in images if "project-context" in image}
            if projects != {name}:
                raise ValueError(f"{target['type']} target set must select only {name}: {sorted(projects)}")
            active = target["type"]
            if selection.get("set"):
                active += "@" + selection["set"]
            targets.append(active)
    if not targets:
        raise ValueError(f"No target set selects {name}")
    return list(dict.fromkeys(targets))


def build_policy(root, name):
    """Read and validate a project's optional firmware build policy."""
    from update_catalog import _read_header
    project = root / "projects" / name
    header = _read_header(project / "README.md")
    policy = header.get("ci")
    if policy is None:
        return None
    if (not isinstance(policy, dict) or set(policy) != {"mode", "reason"}
            or policy["mode"] not in ("metadata_only", "standalone_precompiled")
            or not isinstance(policy["reason"], str) or not policy["reason"].strip()):
        raise ValueError("README ci must contain a supported mode and a nonempty reason")
    if policy["mode"] == "standalone_precompiled":
        if header.get("catalog") is not False:
            raise ValueError("Standalone precompiled projects require catalog: false")
        return policy["mode"], policy["reason"].strip()
    checkpoint = project / "CHECKPOINT.md"
    if (not checkpoint.resolve().is_relative_to(project.resolve())
            or not checkpoint.is_file() or not checkpoint.read_text(encoding="utf-8").strip()):
        raise ValueError("Metadata-only CI requires a nonempty project CHECKPOINT.md")
    return policy["mode"], policy["reason"].strip()


def build_exclusion(root, name):
    policy = build_policy(root, name)
    return policy[1] if policy else None


def check_project(root, name, report):
    import yaml
    from project_config import demo_solution
    import validate_networks as networks
    import validate_benchmarks as benchmarks
    from update_catalog import read_metadata

    project = root / "projects" / name
    solution_path = demo_solution(project)
    mode = reason = None

    def check(label, operation):
        try:
            errors = list(operation())
        except (OSError, ValueError, KeyError, TypeError, SyntaxError, yaml.YAMLError) as error:
            errors = [str(error)]
        return report.add(name, label, errors)

    def readme():
        path = project / "README.md"
        read_metadata(path)
        # The catalog parser checks values; also reject ambiguous duplicate keys.
        text = path.read_text(encoding="utf-8-sig").splitlines()
        end = next(i for i in range(1, len(text)) if text[i].strip() == "---")
        yaml.load("\n".join(text[1:end]), Loader=networks.UniqueKeyLoader)
        return []

    check("README YAML header", readme)
    try:
        policy = build_policy(root, name)
        if policy:
            mode, reason = policy
        report.add(name, "CI build policy")
    except (OSError, ValueError, TypeError, yaml.YAMLError) as error:
        report.add(name, "CI build policy", [str(error)])

    metadata_only = mode == "metadata_only"
    standalone = mode == "standalone_precompiled"
    check("Folder hierarchy", lambda: (f"Missing directory: {directory}/" for directory in DIRECTORIES
                                       if not (metadata_only and directory == "generated")
                                       and not (project / directory).is_dir()))

    def stream_files():
        generated = [PurePosixPath(file) for file in STREAM_FILES if file.startswith("generated/")]
        required = [file for file in STREAM_FILES if not file.startswith("generated/")]
        if standalone:
            cproject = project_file(solution_path, solution(solution_path))
            data = networks.load_yaml(cproject)["project"]
            generated_names = {file.name for file in generated}
            graph_dirs = set()
            for group in data.get("groups", []):
                for entry in group.get("files", []):
                    file = PurePosixPath(entry["file"])
                    if file.parts and file.parts[0] == "generated":
                        if not (project / file).resolve().is_relative_to((project / "generated").resolve()):
                            yield f"Generated file must remain inside generated/: {file}"
                        elif file.name in generated_names:
                            graph_dirs.add(file.parent)
            if not graph_dirs:
                yield "The cproject must reference files from generated/"
            required.extend(folder / file.name for folder in sorted(graph_dirs) for file in generated)
        elif not metadata_only:
            required.extend(generated)
        for file in required:
            if not (project / file).is_file():
                yield f"Missing file: {file}"

    check("CMSIS Stream files", stream_files)
    if metadata_only:
        report.add(name, "Generated CMSIS Stream files", skipped=reason)

    def app():
        tree = ast.parse((project / "app.py").read_text(encoding="utf-8-sig"))
        imports = []
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                imports.extend(alias.name for alias in node.names)
            elif isinstance(node, ast.ImportFrom) and node.level == 0 and node.module:
                imports.append(node.module)
        return [] if any(m == "cmsis_stream" or m.startswith("cmsis_stream.") for m in imports) else [
            "app.py must import cmsis_stream (an actual Python import, not a comment or string)",
        ]

    check("app.py imports CMSIS Stream", app)

    def network():
        return networks.validation_errors(networks.load_yaml(project / "model/network.yml"), networks.validator())

    def caches():
        from quantized_model import method_configs
        network = networks.load_network(project / "model/network.yml")
        errors = []
        for name, settings in method_configs(network).items():
            for key, suffixes in (("graph", {".pt2"}), ("safetensors", {".safetensors", ".safetensor"})):
                if key not in settings:
                    continue
                path = (project / settings[key]).resolve()
                if not path.is_relative_to((project / "model").resolve()):
                    errors.append(f"network.{name}.{key} must refer to a file inside model/")
                elif path.suffix not in suffixes or (not metadata_only and (
                        not path.is_file() or path.stat().st_size == 0)):
                    errors.append(f"network.{name}.{key} must name an existing nonempty {' or '.join(sorted(suffixes))} file: {settings[key]}")
        return errors

    def assets():
        from quantized_model import model_assets
        network = networks.load_network(project / "model/network.yml")
        # The generated PTE is unavailable at this stage. Generation additionally
        # checks overlap with its actual size before publishing the shared layer.
        model_assets(project, network, 0)
        return []

    if standalone:
        report.add(name, "Pre-Vela network configuration, weights and assets", skipped=reason)
    else:
        check("network.yml schema", network)
        check("Saved model paths" if metadata_only else "Saved model graph and tensors", caches)

    if metadata_only:
        def asset_paths():
            network = networks.load_network(project / "model/network.yml")
            return [f"Model asset {name} must remain inside model/" for name, asset in
                    network.get("assets", {}).items() if not (project / asset["file"]).resolve()
                    .is_relative_to((project / "model").resolve())]
        check("Model asset paths", asset_paths)
        report.add(name, "Generated model binaries and asset layout", skipped=reason)
    elif not standalone:
        check("Model assets", assets)
    for path in sorted((project / "model").glob("*benchmark*.y*ml")):
        if path.suffix in {".yml", ".yaml"}:
            check(f"{path.name} schema", lambda path=path: benchmarks.validation_errors(
                benchmarks.load_yaml(path), benchmarks.validator()))

    def linker():
        cproject = project_file(solution_path, solution(solution_path))
        data = networks.load_yaml(cproject)["project"]
        scripts = [item["script"] for item in data.get("linker", []) if "script" in item]
        if not scripts:
            return ["The cproject must declare a project-local linker script"]
        errors = []
        for script in scripts:
            path = (project / script).resolve()
            if not path.is_relative_to(project.resolve()) or not path.is_file():
                errors.append(f"Missing project-local linker script: {script}")
        return errors

    check("Project linker script", linker)
    def target_sets():
        config = solution(solution_path)
        build_targets(config, project_file(solution_path, config))
        return []

    check("CMSIS demo solution target sets", target_sets)


def command(root, report, project, label, args):
    """Stream full command output and preserve it for the downloadable report."""
    index = len(report.data["checks"])
    filename = f"command-{index:03d}.log"
    print(f"+ {shlex.join(map(str, args))}", flush=True)
    with (report.directory / filename).open("w", encoding="utf-8") as log:
        log.write("$ " + shlex.join(map(str, args)) + "\n")
        try:
            process = subprocess.Popen(list(map(str, args)), cwd=root, stdout=subprocess.PIPE,
                                       stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
            with process.stdout:
                for line in process.stdout:
                    print(line, end="", flush=True)
                    log.write(line)
            code = process.wait()
            errors = [f"Command exited with status {code}"] if code else []
        except OSError as error:
            errors = [str(error)]
            log.write(str(error) + "\n")
    if errors:
        diagnostics = (report.directory / filename).read_text(encoding="utf-8").splitlines()[1:]
        errors.extend(dict.fromkeys(line for line in diagnostics if re.search(r"\berror\b|^FAILED:", line, re.I)))
    return report.add(project, label, errors, filename)


def build(root, names, report):
    import yaml
    from project_config import demo_solution

    enabled = []
    for name in names:
        try:
            reason = build_exclusion(root, name)
        except (OSError, ValueError, TypeError) as error:
            report.add(name, "CI build policy", [str(error)])
            continue
        if reason:
            report.add(name, "Firmware generation and builds", skipped=reason)
        else:
            enabled.append(name)
    if not enabled:
        return
    for label, args in (
        ("CMSIS-Toolbox version", ["cbuild", "--version"]),
        ("Build environment", ["cbuild", "list", "environment"]),
        ("Compiler toolchains", ["cbuild", "list", "toolchains", "--verbose"]),
    ):
        if not command(root, report, "Environment", label, args):
            return
    installed_pins = set()
    for name in enabled:
        solution_path = demo_solution(root / "projects" / name)
        try:
            config = solution(solution_path)
            cproject = project_file(solution_path, config)
            targets = build_targets(config, cproject)
            pins = [p["pack"] for p in config["packs"]
                    if p["pack"].startswith("PyTorch::ExecuTorch@")]
            if len(pins) != 1:
                raise ValueError("Pin exactly one ExecuTorch runtime pack in the solution")
        except (OSError, ValueError, KeyError, TypeError, yaml.YAMLError) as error:
            report.add(name, "Build selection", [str(error)])
            continue
        # The exporter needs the pack before the AI layer exists. cbuild --packs
        # can install the remaining packs once the layer is ready.
        pin = pins[0]
        if pin not in installed_pins:
            if not command(root, report, name, "ExecuTorch runtime pack",
                           ["cpackget", "add", "-a", pin]):
                continue
            installed_pins.add(pin)
        # Keep CI builds sequential; each cproject references its own AI layer.
        graph_ok = command(root, report, name, "Generate CMSIS Stream graph",
                           [sys.executable, cproject.parent / "app.py"])
        mlops_ok = command(root, report, name, "Generate CMSIS MLOps",
                           ["cbuild", "setup", solution_path.relative_to(root), "--active", targets[0],
                            "--toolchain", "CLANG", "--packs"])
        layer_ok = mlops_ok and command(root, report, name, "Generate project AI layer",
                           [sys.executable, root / "scripts/create_ai_layer.py",
                            "--solution", solution_path, "--project", cproject])
        if not graph_ok or not layer_ok:
            report.add(name, "LLVM build", ["Build skipped because project generation failed"])
            continue
        for target in targets:
            command(root, report, name, f"LLVM build: {target}",
                    ["cbuild", solution_path.relative_to(root), "--active", target,
                     "--toolchain", "CLANG", "--packs"])


def finish(report):
    steps = json.loads(os.environ.get("CI_STEPS", "{}"))
    setup_logs = {"system": "system-setup.log", "executorch": "python-setup.log"}
    for name, step in steps.items():
        if step.get("outcome") == "failure":
            log = setup_logs.get(name)
            if log and not (report.directory / log).is_file():
                log = None
            report.add("Workflow", name, [f"Step '{name}' failed. See the Actions job log."], log=log)
    if report.data["projects"] and steps and steps.get("build", {}).get("outcome") == "skipped":
        report.add("Workflow", "LLVM builds", ["Builds were skipped because a required setup step failed."])
    _, failed = report.markdown()
    if summary := os.environ.get("GITHUB_STEP_SUMMARY"):
        with Path(summary).open("a", encoding="utf-8") as stream:
            stream.write(f"# Project validation\n\nResult: **{'FAIL' if failed else 'PASS'}**\n\n")
            stream.write("Download **project-validation-report** for `validation-errors.md` and command logs.\n\n")
            for item in report.data["checks"]:
                if item["errors"]:
                    stream.write(f"- FAIL: {item['project']} / {item['check']}\n")
    return int(failed)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("select", "validate", "build", "report"))
    parser.add_argument("--report-dir", type=Path, default=ROOT / "ci-reports")
    args = parser.parse_args(argv)
    report = Report(args.report_dir)
    first_check = len(report.data["checks"])
    try:
        if args.action == "select":
            select(ROOT, report)
        elif args.action == "validate":
            for name in report.data["projects"]:
                check_project(ROOT, name, report)
        elif args.action == "build":
            build(ROOT, report.data["projects"], report)
        else:
            return finish(report)
    except Exception as error:
        report.add("Workflow", args.action, [f"{type(error).__name__}: {error}"])
    finally:
        report.markdown()
    return int(any(item["errors"] for item in report.data["checks"][first_check:]))


if __name__ == "__main__":
    raise SystemExit(main())
