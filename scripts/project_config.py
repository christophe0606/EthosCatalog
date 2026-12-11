# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Resolve an explicit or CMSIS UI-selected application and its network settings."""
import json
from pathlib import Path

import yaml

from validate_networks import load_network
from quantized_model import method_configs, primary_pte_path

ROOT = Path(__file__).resolve().parents[1]
# Existing quantizers use this as their optional --solution argument default.
DEFAULT_SOLUTION = None


def _project_name(path):
    return Path(path).stem.removesuffix(".cproject")


def demo_solution(project_dir):
    """Locate the build entry point beside a demo's cproject."""
    return project_dir / f"{project_dir.name}.csolution.yml"


def model_inputs_record(solution_file, project_dir, network, config_file):
    """Keep the solution's model inputs in sync when a variant is selected."""
    text = solution_file.read_bytes().decode("utf-8")
    record = yaml.safe_load(text)["solution"]["mlops"]["model"]
    inputs = []
    for name, settings in method_configs(network).items():
        item = {"name": name,
                "file": (project_dir / settings["graph"]).relative_to(solution_file.parent).as_posix()}
        if "safetensors" in settings:
            item["safetensors"] = (project_dir / settings["safetensors"]).relative_to(solution_file.parent).as_posix()
        if not settings.get("delegate", True):
            item["cpu"] = "Cortex-M55"
        inputs.append(item)
    inputs.extend({"name": name, "file": (project_dir / asset["file"]).relative_to(solution_file.parent).as_posix()}
                  for name, asset in network.get("assets", {}).items() if Path(asset["file"]).suffix == ".pte")
    record["input"] = inputs
    if config_file == project_dir / "model/network.yml":
        record.pop("network", None)
    else:
        record["network"] = config_file.relative_to(solution_file.parent).as_posix()

    node = yaml.compose(text)
    for key in ("solution", "mlops"):
        node = next(value for child, value in node.value if child.value == key)
    key, value = next((key, value) for key, value in node.value if key.value == "model")
    lines = text.splitlines(keepends=True)
    start, end = key.start_mark.line, value.end_mark.line
    if value.end_mark.index == len(text):
        end = len(lines)
    while end > start + 1 and (not lines[end - 1].strip() or lines[end - 1].lstrip().startswith("#")):
        end -= 1
    newline = "\r\n" if "\r\n" in text else "\n"
    lines[start:end] = ["    " + line + newline for line in yaml.safe_dump({"model": record}, sort_keys=False).splitlines()]
    return "".join(lines).encode("utf-8")


def catalog_root(solution_file):
    """Keep generated manifests and output paths relative to the catalog."""
    directory = solution_file.parent
    return directory.parents[1] if directory.parent.name == "projects" else directory


def _default_solution(project):
    if project is not None:
        path = Path(project)
        if path.parent == Path(".") and not path.is_absolute():
            return demo_solution(ROOT / "projects" / _project_name(path))
        if not path.is_absolute() and path.parts[0] == "projects":
            path = ROOT / path
        return demo_solution(path.resolve().parent)

    settings_file = ROOT / ".vscode/cmsis.json"
    if settings_file.is_file():
        settings = json.loads(settings_file.read_text(encoding="utf-8"))
        if active := settings.get("activeSolution"):
            return settings_file.parent / active
    raise ValueError("Select a CMSIS solution or pass --solution or --project")


def _selected_contexts(solution_file, solution):
    """Read persisted UI target-set selection, then legacy CLI build selection.

    Use the input target set rather than generated build artefacts, which can
    still describe the previous selection before the next CMSIS build.
    """
    for workspace in solution_file.parents:
        settings_file = workspace / ".vscode/cmsis.json"
        if not settings_file.is_file():
            continue
        settings = json.loads(settings_file.read_text(encoding="utf-8"))
        key = solution_file.relative_to(workspace).as_posix().rsplit(".csolution.", 1)[0]
        selection = settings.get("targetSet", {}).get(key)
        if selection is None:
            continue
        target_name = selection.get("activeTargetType")
        target = next((t for t in solution.get("target-types", []) if t["type"] == target_name), None)
        if target is None:
            raise ValueError(f"CMSIS selected target {target_name!r} is not in {solution_file.name}")
        sets = target.get("target-set", [])
        if not sets:
            return []
        index = selection.get(target_name, -1)
        # Match the extension: an absent/out-of-range index selects the unnamed
        # set when present, otherwise the first set.
        if type(index) is not int or not 0 <= index < len(sets):
            index = next((i for i, item in enumerate(sets) if not item.get("set")), 0)
        return [image["project-context"] for image in sets[index].get("images", [])
                if "project-context" in image]
    build_set = solution_file.with_name(solution_file.name.rsplit(".csolution.", 1)[0] + ".cbuild-set.yml")
    if build_set.is_file():
        data = yaml.safe_load(build_set.read_text(encoding="utf-8"))["cbuild-set"]
        return [item["context"] for item in data["contexts"]]
    return None


def _resolve_project(solution_file, solution, project):
    projects = [(solution_file.parent / item["project"]).resolve()
                for item in solution.get("projects", []) if "project" in item]
    if project is not None:
        # Accept solution-relative paths and the original catalog-relative paths.
        paths = {(directory / project).resolve()
                 for directory in (solution_file.parent, catalog_root(solution_file))}
        matches = [p for p in projects if p in paths or _project_name(p) == str(project)]
    else:
        contexts = _selected_contexts(solution_file, solution)
        if contexts is None:
            matches = projects if len(projects) == 1 else []
        else:
            names = {context.split("+", 1)[0].split(".", 1)[0] for context in contexts}
            unknown = names - {_project_name(p) for p in projects}
            if unknown:
                raise ValueError(f"CMSIS selection references projects not listed in the solution: {sorted(unknown)}")
            # Utility projects such as the flash loader have no network config.
            matches = [p for p in projects if _project_name(p) in names
                       and (p.parent / "model/network.yml").is_file()]
    if len(matches) != 1:
        raise ValueError("Select exactly one application in the CMSIS UI target set, "
                         "or pass --project <name-or-cproject-path>. "
                         f"Available projects: {', '.join(_project_name(p) for p in projects)}")
    return matches[0]


def selected_project(solution_file=DEFAULT_SOLUTION, project=None):
    if solution_file is None:
        solution_file = _default_solution(project)
    solution_file = Path(solution_file).resolve()
    solution = yaml.safe_load(solution_file.read_text(encoding="utf-8"))["solution"]
    project_file = _resolve_project(solution_file, solution, project)
    if not project_file.is_file():
        raise ValueError(f"Selected project does not exist: {project_file}")
    config_file = project_file.parent / "model/network.yml"
    if model_config := solution.get("mlops", {}).get("model", {}).get("network"):
        config_file = (solution_file.parent / model_config).resolve()
        if not config_file.is_relative_to(project_file.parent / "model"):
            raise ValueError(f"{solution_file}: mlops.model.network must stay inside the selected project's model directory")
    network = load_network(config_file)
    primary_pte_path(project_file.parent, network)
    paths = {key: network[key] for key in ("model", "quantize")}
    for name, settings in method_configs(network).items():
        paths.update({f"{name}.{key}": settings[key] for key in ("graph", "safetensors") if key in settings})
    paths.update({f"assets.{name}.file": asset["file"] for name, asset in network.get("assets", {}).items()})
    for key, value in paths.items():
        path = (project_file.parent / value).resolve()
        if not path.is_relative_to(project_file.parent):
            raise ValueError(f"{config_file}: {key} must remain inside its project")
    return solution_file, solution, project_file, config_file, network
