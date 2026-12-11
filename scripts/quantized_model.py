# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Shared cache I/O and compiler configuration; quantization belongs to projects."""
import argparse
import hashlib
import os
import shlex
import zlib
from pathlib import Path


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def method_configs(network):
    """Resolve named caches while preserving single-graph forward settings."""
    if "methods" not in network:
        return {"forward": network}
    return {name: {**network, **settings} for name, settings in network["methods"].items()}


def cache_provenance(project_dir, network):
    """Bind generation/flash records to every saved method graph and tensor file."""
    if "methods" not in network:
        return {key + "_sha256": sha256(project_dir / network[key])
                for key in ("graph", "safetensors") if key in network}
    return {"method_caches": {
        name: {key + "_sha256": sha256(project_dir / settings[key])
               for key in ("graph", "safetensors") if key in settings}
        for name, settings in method_configs(network).items()
    }}


def primary_pte_path(project_dir, network):
    path = (project_dir / network.get("pte", "ai_layer/model.pte")).resolve()
    if path.suffix != ".pte" or not path.is_relative_to((project_dir / "ai_layer").resolve()):
        raise ValueError("The primary PTE must be a .pte file inside ai_layer/")
    return path


def model_assets(project_dir, network, pte_size):
    """Validate asset placement and bind bytes to generation/flash provenance."""
    if not network.get("assets"):
        return {}
    if not network["flash_ospi"]:
        raise ValueError("Additional model assets require OSPI storage")
    base, limit = network["ospi"]["address"], network["ospi"]["size"]
    ranges = [(base, base + pte_size, "PTE")]
    result = {}
    for name, asset in network["assets"].items():
        path = (project_dir / asset["file"]).resolve()
        in_model = path.is_relative_to((project_dir / "model").resolve())
        beside_primary = ("pte" in network and path.suffix == ".pte"
                          and path.parent == primary_pte_path(project_dir, network).parent)
        if not (in_model or beside_primary):
            raise ValueError(f"Model asset {name} must remain inside model/ or be a .pte beside the primary PTE")
        data = path.read_bytes()
        address = asset["address"]
        end = address + len(data)
        if not data or address < base or end > base + limit:
            raise ValueError(f"Model asset {name} is empty or exceeds the OSPI partition")
        for start, stop, other in ranges:
            if address < stop and start < end:
                raise ValueError(f"Model asset {name} overlaps {other}")
        ranges.append((address, end, name))
        result[name] = {"file": asset["file"], "address": address, "size": len(data),
                        "sha256": hashlib.sha256(data).hexdigest(), "crc32": zlib.crc32(data)}
    return result


def mlops_path(solution_file):
    """Locate the CMSIS-Toolbox output beside its source solution."""
    solution_file = Path(solution_file)
    return solution_file.with_name(solution_file.name.rsplit(".csolution.", 1)[0] + ".cbuild-mlops.yml")


def load_mlops(solution_file):
    """Read the generated MLOps file required by project conversion."""
    import yaml
    generated = mlops_path(solution_file)
    if not generated.is_file():
        raise ValueError(f"Missing {generated}. Run CMSIS setup or build for {solution_file.name}.")
    return yaml.safe_load(generated.read_text(encoding="utf-8"))["cbuild-mlops"]


def compile_spec(solution_file):
    """Build the ExecuTorch spec from current CMSIS-Toolbox MLOps output."""
    import yaml
    from executorch.backends.arm.ethosu import EthosUCompileSpec

    solution_file = Path(solution_file).resolve()
    generated = mlops_path(solution_file)
    refresh = f"Run CMSIS setup or build for {solution_file.name} to regenerate {generated.name}."
    mlops = load_mlops(solution_file)
    source = yaml.safe_load(solution_file.read_text(encoding="utf-8"))["solution"]["mlops"]
    vela = mlops["vela"]
    declared = source["vela"]
    npu = source["npu"]
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False, exit_on_error=False)
    parser.add_argument("--accelerator-config", dest="target")
    parser.add_argument("--system-config")
    parser.add_argument("--memory-mode")
    options, extra = parser.parse_known_args(shlex.split(vela.get("options", "")))
    extra.extend(shlex.split(vela.get("misc", "")))
    if not (ini_file := vela.get("ini")):
        raise ValueError(f"{generated}: CMSIS did not resolve a Vela INI. {refresh}")
    ini = (generated.parent / ini_file).resolve()
    declared_ini = declared.get("ini")
    expected = {"target": f"{npu['type'].lower()}-{npu['macs']}",
                "system_config": declared["system"], "memory_mode": declared["memory"]}
    if (vars(options) != expected or (declared_ini and ini != (solution_file.parent / declared_ini).resolve())
            or extra != shlex.split(declared.get("misc", ""))):
        raise ValueError(f"Stale Vela settings in {generated}. {refresh}")
    reserved = {"--accelerator-config", "--system-config", "--memory-mode", "--config", "--output-format", "--output-dir"}
    if reserved.intersection(flag.partition("=")[0] for flag in extra):
        raise ValueError(f"{solution_file}: mlops.vela.misc duplicates an option managed by ExecuTorch")
    if "--optimise" in extra:
        index = extra.index("--optimise")
        if index + 1 == len(extra) or extra[index + 1] not in {"Size", "Performance"}:
            raise ValueError(f"{solution_file}: --optimise requires Size or Performance")
        extra[index:index + 2] = [f"--optimise={extra[index + 1]}"]
    if not ini.is_file():
        raise ValueError(f"{generated}: Vela INI does not exist: {ini}")
    kwargs = {**vars(options), "config_ini": str(ini), "extra_flags": extra}
    print(f"[ai_layer] Vela: {kwargs}", flush=True)
    return EthosUCompileSpec(**kwargs)


def vela_provenance(spec, project_dir):
    """Describe the effective Vela settings for the network's PTE record."""
    flags = dict(flag.split("=", 1) for flag in spec.compiler_flags if "=" in flag)
    ini = Path(flags["--config"])
    record = {"ini": Path(os.path.relpath(ini, project_dir)).as_posix(),
              "system_config": flags["--system-config"], "memory_mode": flags["--memory-mode"]}
    if "--optimise" in flags:
        record["optimise"] = flags["--optimise"]
    known = {"--config", "--accelerator-config", "--system-config", "--memory-mode", "--output-format", "--optimise"}
    extra = [flag for flag in spec.compiler_flags if flag.partition("=")[0] not in known]
    if extra:
        record["extra_flags"] = extra
    return record


def save_quantized_program(program, target, project_dir, network):
    """Save the project's quantized graph and tensors before delegate compilation."""
    import torch
    from safetensors.torch import save_file
    weights_file = project_dir / network["safetensors"]
    graph_file = project_dir / network["graph"]
    tensors = {f"state.{key}": value.detach().cpu().contiguous().clone()
               for key, value in program.state_dict.items()}
    tensors.update({f"constant.{key}": value.detach().cpu().contiguous().clone()
                    for key, value in program.constants.items() if isinstance(value, torch.Tensor)})
    weights_file.parent.mkdir(parents=True, exist_ok=True)
    graph_file.parent.mkdir(parents=True, exist_ok=True)
    torch.export.save(program, graph_file)
    save_file(tensors, weights_file, metadata={
        "format": "ethos-catalog-quantized-v1", "target": target,
        "graph_sha256": sha256(graph_file),
        "source_sha256": sha256(project_dir / network["model"]),
        "quantizer_sha256": sha256(project_dir / network["quantize"]),
    })


def load_quantized_program(target, project_dir, network):
    """Restore a quantized cache without importing its source model or quantizer."""
    import torch
    from safetensors import safe_open
    from safetensors.torch import load_file
    # PT2 stores operator names. Register the ExecuTorch libraries before deserialization.
    import torchao.quantization.pt2e.quantize_pt2e  # noqa: F401
    import executorch.kernels.quantized  # noqa: F401
    import executorch.kernels.portable  # noqa: F401
    import executorch.backends.cortex_m.ops.operators  # noqa: F401
    import executorch.exir.passes.dim_order_ops_registry  # noqa: F401
    import executorch.exir.passes._device_copy_ops_registry  # noqa: F401
    graph_file = project_dir / network["graph"]
    if "safetensors" not in network:
        return torch.export.load(graph_file)
    weights_file = project_dir / network["safetensors"]
    if not weights_file.is_file() or not graph_file.is_file():
        raise ValueError("Quantized cache needs safetensors and its companion .pt2 graph; run --quantize")
    with safe_open(weights_file, framework="pt", device="cpu") as cache:
        metadata = cache.metadata() or {}
    if metadata.get("format") != "ethos-catalog-quantized-v1" or metadata.get("target") != target:
        raise ValueError("Quantized cache format/accelerator differs; run --quantize")
    if metadata.get("graph_sha256") != sha256(graph_file):
        raise ValueError("Quantized graph differs from its safetensors cache; run --quantize")
    program = torch.export.load(graph_file)
    # Detach from the file mapping so a project quantizer can replace the cache
    # later in the same process on Windows.
    tensors = {key: value.clone() for key, value in load_file(weights_file).items()}
    state = {key.removeprefix("state."): value for key, value in tensors.items() if key.startswith("state.")}
    constants = {key.removeprefix("constant."): value for key, value in tensors.items()
                 if key.startswith("constant.")}
    expected_constants = {key: value for key, value in program.constants.items() if isinstance(value, torch.Tensor)}
    if set(state) != set(program.state_dict) or set(constants) != set(expected_constants):
        raise ValueError("Quantized cache state/constants differ from graph; run --quantize")
    for cached, original in ((state, program.state_dict), (constants, expected_constants)):
        for key, value in cached.items():
            if value.shape != original[key].shape or value.dtype != original[key].dtype:
                raise ValueError(f"Quantized cache shape/type differs for {key}; run --quantize")
    # Exported parameter inputs must remain Parameters when torch un-lifts them.
    for key, value in state.items():
        original = program.state_dict[key]
        program.state_dict[key] = (torch.nn.Parameter(value, requires_grad=original.requires_grad)
                                   if isinstance(original, torch.nn.Parameter) else value)
    program.constants.update(constants)
    print(f"[ai_layer] reusing {weights_file} (no quantization)", flush=True)
    return program
