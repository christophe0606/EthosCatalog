# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Record OCRia DevKit-E8 method measurements from a complete UART capture."""

import argparse
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
import shlex
from statistics import mean, median
from zlib import crc32

import yaml

PROJECT = Path(__file__).resolve().parents[1]
VARIANTS = {
    "fully_quantized": ("A8W8", "A8W8"),
    "fully_accurate": ("A8W8", "A16W8"),
    "lower_accuracy": ("A8W4", "A8W4"),
}
METHODS = {
    "detect": ("Text-line probability map from an RGB page", [1, 3, 320, 320], [1, 1, 160, 160], 1),
    "recognize": ("Latin CTC scores from an independent line crop", [1, 1, 48, 320], [1, 819, 80], 3),
}
MRAM_BASE = 0x80300000
OSPI_BASE = 0xC0000000


def fields(line):
    return dict(token.split("=", 1) for token in shlex.split(line))


def capture(log):
    header = None
    methods = {}
    samples = {method: [] for method in METHODS}
    for line in log.read_text(encoding="utf-8").splitlines():
        tag, _, value = line.partition(" ")
        if tag == "OCRIA_BENCH":
            if header is not None:
                raise ValueError("Each capture must contain exactly one benchmark run")
            header = fields(value)
        elif tag in ("OCRIA_METHOD", "OCRIA_SAMPLE"):
            method, _, value = value.partition(" ")
            if tag == "OCRIA_SAMPLE":
                samples[method].append(fields(value))
            else:
                methods[method] = fields(value)
    if not header or header["crc32"] != header["expected_crc32"]:
        raise ValueError("Capture lacks a verified model CRC")
    return header, methods, samples


def result(args, variant, method, generation, header, data, samples):
    operation, inputs, outputs, warmup = METHODS[method]
    timer, npu = (int(header[key]) for key in ("timer_hz", "npu_hz"))
    if len(samples) != 9 or len(samples) != int(data["completed"]) or not timer or not npu:
        raise ValueError(f"Incomplete {method} measurements")
    cycles = [int(sample["cycles"]) for sample in samples]
    ticks = [int(sample["ticks"]) for sample in samples]
    if any(int(s["calls"]) != 1 or int(s["overflow"]) or s["active"] != s["cycles"]
           for s in samples) or not min(cycles):
        raise ValueError(f"Invalid {method} PMU measurements")
    if int(header["crc32"], 16) != generation["pte_crc32"]:
        raise ValueError(f"Capture is for a different variant than {variant}")
    if args.mram:
        _, baselines, baseline_samples = capture(PROJECT / "model/benchmark_a8w4.txt")
        reference = baseline_samples[method]
        if len(reference) != len(samples) or int(header["status"]) or int(data["status"]):
            raise ValueError(f"MRAM {method} failed")
        for actual, expected in zip(samples, reference, strict=True):
            keys = ("fixture", "weights_bytes", "arena_bytes", "matches", "mask_iou", "box_iou", "text")
            weights = int(actual["weights"], 16)
            arena = int(actual["arena"], 16)
            if (any(actual[key] != expected[key] for key in keys)
                    or weights != int(expected["weights"], 16) - OSPI_BASE + MRAM_BASE
                    or weights + int(actual["weights_bytes"]) > MRAM_BASE + generation["pte_bytes"]
                    or not 0x02000000 <= arena < arena + int(actual["arena_bytes"]) <= 0x02400000
                    or data["planned"] != baselines[method]["planned"]):
                raise ValueError(f"MRAM {method} differs from A8W4 OSPI placement or fixture results")
    pte = f"ai_layer/{variant}/model.pte"
    platform = {
        "os": "RTX5", "cpu": "Cortex-M55",
        "memory": {"weights": {"type": "MRAM" if args.mram else "OSPI1"}, "activations": {"type": "SRAM0"}},
    }
    time = {
        "ms": median(cycles) * 1000 / npu, "cycles": median(cycles), "statistic": "median",
        "min_cycles": min(cycles), "max_cycles": max(cycles), "mean_cycles": mean(cycles),
        "forward_ms": median(ticks) * 1000 / timer, "forward_timer_hz": timer,
        "cycles_samples": cycles, "forward_ticks_samples": ticks,
    }
    memory = {
        "model_bytes": generation["pte_bytes"],
        "input_tensor_bytes": 4 * inputs[1] * inputs[2] * inputs[3],
        "ethos": {"weights_region_bytes": int(samples[0]["weights_bytes"]),
                  "arena_region_bytes": int(samples[0]["arena_bytes"])},
        "executorch": {"method_pool_peak_bytes": int(data["method_peak"]),
                       "temp_pool_peak_bytes": int(data["temp_peak"])},
    }
    if args.ospi_mhz:
        platform["memory"]["weights"].update(clock_mhz=args.ospi_mhz, clock_source=args.clock_source)
    target = "Benchmark_MRAM" if args.mram else "Benchmark"
    run = {
        "recorded_at": args.recorded_at.isoformat(),
        "context": f"ocria_nano.{target}+DevKit-E8", "target": f"DevKit-E8@{target}",
        "device": "AE822FA0E5597LS0", "core": "Cortex-M55", "npu": "Ethos-U85", "macs": 256,
        "compiler": "AC6", "optimize": "-O3 -ffast-math", "build_job": args.build_job,
        "npu_clock_mhz": npu / 1_000_000, "warmup": warmup, "samples": len(samples),
        "pmu_cross_check": "Cycle counter and active-cycle event agree on every invocation.",
        "pmu_overflow": 0, "npu_invocations_per_forward": 1,
        "test_result": "PASS" if not int(data["status"]) else "FAIL",
        "model_sha256": generation["pte_sha256"],
        "input": "RGB565 upright Latin page" if method == "detect" else "Three fixed ONNX line crops from the RGB565 page",
        "timing_scope": "One warmed ExecuTorch execute call including CPU operators and the Ethos delegate. PMU covers the same call's NPU work. Pixel packing and decoding are outside the timer.",
        "uart_run": args.log.resolve().relative_to(PROJECT).as_posix(),
        "measurement_source": "DevKit-E8 UART, RTX system timer and Ethos PMU",
    }
    if args.mram:
        vela = generation["vela"]
        run["measurement_source"] += (
            f'. Unchanged PTE compiled by Vela {vela["version"]} with '
            f'{vela["system_config"]} and {vela["memory_mode"]}.'
        )
        run["uart"] = (
            f'{float(samples[0]["mask_iou"]):.2%} mask IoU, '
            f'{float(samples[0]["box_iou"]):.2%} minimum box IoU, '
            f'{samples[0]["matches"]} boxes on each invocation'
            if method == "detect" else f"{len(samples)}/{len(samples)} exact strings"
        )
    return {
        "network": {
            "name": method, "operation": operation, "variant": variant, "pte": pte,
            "method": method, "input_shape": inputs, "output_shape": outputs,
            "float_boundary": True, "quantization": VARIANTS[variant][list(METHODS).index(method)],
        },
        "benchmark": [{"platform": platform, "measurements": {"memory": memory, "time": time}, "run": run}],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=VARIANTS)
    parser.add_argument("log", type=Path)
    parser.add_argument("--build-job", required=True)
    parser.add_argument("--recorded-at", type=datetime.fromisoformat, required=True)
    parser.add_argument("--ospi-mhz", type=float)
    parser.add_argument("--mram", action="store_true", help="Record relocated A8W4 after checking OSPI fixture parity")
    parser.add_argument("--clock-source", default="DevKit-E8 OSPI controller configuration")
    args = parser.parse_args()
    if args.recorded_at.tzinfo is None:
        parser.error("--recorded-at must include the UTC offset")
    if args.mram and (args.variant != "lower_accuracy" or args.ospi_mhz is not None):
        parser.error("--mram requires lower_accuracy and accepts no OSPI clock")

    layer = PROJECT / "ai_layer" / args.variant
    generation = json.loads((layer / "generation.json").read_text(encoding="utf-8"))
    model = (layer / "model.pte").read_bytes()
    generation["pte_crc32"] = crc32(model)
    if args.mram and (
            generation["pte_crc32"] != 0xCC7DC7A3
            or sha256(model).hexdigest() != generation["pte_sha256"]
            or len(model) != generation["pte_bytes"]):
        raise ValueError("MRAM measurement requires the unchanged A8W4 PTE")
    header, methods, samples = capture(args.log)
    entries = [result(args, args.variant, method, generation, header, methods[method], samples[method])
               for method in METHODS]
    output = PROJECT / "model/benchmark.yml"
    if output.exists():
        previous = yaml.safe_load(output.read_text(encoding="utf-8"))["benchmarks"]["networks"]
        for entry in entries:
            network = entry["network"]
            match = next((item for item in previous
                          if all(item["network"].get(key) == network[key] for key in ("variant", "name", "method"))),
                         None)
            if match is None:
                if args.mram:
                    raise ValueError("MRAM entry requires an existing A8W4 method record")
                previous.append(entry)
                continue
            if args.mram and not any(
                    prior["run"].get("target") == "DevKit-E8@Benchmark"
                    and prior["run"].get("model_sha256") == generation["pte_sha256"]
                    for prior in match["benchmark"]):
                raise ValueError("MRAM entry requires a measured OSPI configuration with the same PTE")
            config = entry["benchmark"][0]
            target = config["run"]["target"]
            for index, prior in enumerate(match["benchmark"]):
                if prior["run"].get("target") == target:
                    match["benchmark"][index] = config
                    break
            else:
                match["benchmark"].append(config)
        entries = previous
    output.write_text(yaml.safe_dump({"benchmarks": {"networks": entries}}, sort_keys=False), encoding="utf-8")


if __name__ == "__main__":
    main()
