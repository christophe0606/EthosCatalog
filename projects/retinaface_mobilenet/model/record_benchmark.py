#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Validate a CMSIS UART capture and write the per-variant forward benchmark."""

import argparse
from csv import DictReader
from datetime import datetime, timezone
from hashlib import sha256
import json
from pathlib import Path
from statistics import mean, median
import sys
import zlib

import yaml

MODEL = Path(__file__).resolve().parent
PROJECT = MODEL.parent
sys.path.insert(0, str(PROJECT.parents[1] / "scripts"))
from validate_benchmarks import validation_errors, validator

VARIANTS = {
    "fully_accurate": "A16W8 FP32 input",
    "fully_quantized": "A8W8 INT8 input",
    "lower_accuracy": "A8W4 INT8 input",
}
SCOPE = ("One loaded ExecuTorch forward call from invocation through return. Includes CPU and "
         "delegate execution. Excludes model loading, RGB565 conversion, argument construction "
         "and box decoding. Ethos PMU time is included in wall time.")


def read_report(path):
    reports = {"RETINAFACE_SAMPLE": []}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        words = line.split()
        if not words or words[0] not in ("RETINAFACE_BENCH", "RETINAFACE_MEMORY", "RETINAFACE_SAMPLE"):
            continue
        if words[0] == "RETINAFACE_BENCH":
            # CMSIS Load and Run can each boot the image. Use the last boot's measurement.
            reports = {"RETINAFACE_SAMPLE": []}
        fields = {}
        for word in words[1:]:
            name, value = word.split("=", 1)
            fields[name] = float(value) if name == "min_iou" else int(value, 0)
        if words[0] == "RETINAFACE_SAMPLE":
            reports[words[0]].append(fields)
        else:
            reports[words[0]] = fields
    return reports["RETINAFACE_BENCH"], reports["RETINAFACE_MEMORY"], reports["RETINAFACE_SAMPLE"]


def vela_estimate(variant, converted):
    summary_path = f"evidence/vela_{variant}.csv"
    with (MODEL / summary_path).open(encoding="utf-8", newline="") as source:
        summary = next(DictReader(source))
    duration = float(summary["inference_time"])
    bandwidth = {}
    for key, memory, area in (("sram", "SRAM0", "sram"),
                              ("weights", "MRAM", "off_chip_flash")):
        total = int(summary[f"{area}_total_bytes"])
        bandwidth[key] = {
            "memory": memory, "vela_memory_area": area,
            "total_bytes_per_inference": total // int(summary["batch_size"]),
            "average_bytes_per_second": total / duration,
            "design_peak_bytes_per_second": float(summary[f"{area}_bandwidth"]) * 2**30,
        }
    ini = ".cmsis/ensemble_vela.ini"
    return {"vela": {
        "ini": ini, "ini_sha256": sha256((PROJECT / ini).read_bytes()).hexdigest(),
        "system_config": summary["system_config"], "memory_mode": summary["memory_mode"],
        "version": converted["vela_version"], "accelerator_config": summary["accelerator_configuration"],
        "model_sha256": converted["pte_sha256"], "summary": summary_path,
        "cycles": int(summary["cycles_total"]), "time_ms": duration * 1_000, "bandwidth": bandwidth,
    }}


def record(variant, capture, firmware, build_job, execution_job):
    banner, memory, samples = read_report(capture)
    pte_relative = f"ai_layer/{variant}/model.pte"
    pte = (PROJECT / pte_relative).read_bytes()
    if banner["status"] or banner["completed"] != 5 or len(samples) != 5:
        raise ValueError(f"Benchmark did not pass five measured forwards: {banner}")
    if not banner["model_verified"] or banner["model_crc32"] != zlib.crc32(pte):
        raise ValueError("On-board PTE CRC disagrees with selected model")
    if not all(s["delegates"] == 1 and s["cycles"] == s["active_cycles"] > 0 and
               s["overflow"] == 0 and s["ticks"] > 0 and s["boxes"] == 16 and
               0.5 <= s["min_iou"] <= 1.0 for s in samples):
        raise ValueError("Invalid PMU, elapsed time or FP32 box match")
    conversion_name = f"evidence/{variant}.json"
    converted = json.loads((MODEL / conversion_name).read_text(encoding="utf-8"))
    vela = converted["vela_estimate"]
    pte_hash = sha256(pte).hexdigest()
    if pte_hash != converted["pte_sha256"]:
        raise ValueError("PTE differs from its conversion evidence")
    if not (0x80200000 <= memory["weights_address"] and
            memory["weights_address"] + memory["weights_bytes"] <= 0x80400000 and
            0x02000000 <= memory["arena_address"] and
            memory["arena_address"] + memory["arena_bytes"] <= 0x02400000 and
            memory["arena_bytes"] == vela["scratch_bytes"] and
            memory["weights_bytes"] == vela["packed_weights_bytes"]):
        raise ValueError("On-board Ethos regions disagree with the compiled model")

    cycles = [sample["cycles"] for sample in samples]
    ticks = [sample["ticks"] for sample in samples]
    wall_ms = 1_000 * median(ticks) / banner["timer_hz"]
    npu_ms = 1_000 * median(cycles) / banner["npu_hz"]
    if not wall_ms >= npu_ms > 0:
        raise ValueError("The measured wall time must include Ethos time")
    artifact = f"evidence/board_{variant}.json"
    firmware_hash = sha256(firmware.read_bytes()).hexdigest()
    recorded_at = datetime.now(timezone.utc).isoformat()
    minimum_iou = min(sample["min_iou"] for sample in samples)
    capture_evidence = {
        "recorded_at": recorded_at, "build_job": build_job, "execution_job": execution_job,
        "firmware_sha256": firmware_hash, "pte_sha256": pte_hash, "pte": pte_relative,
        "method": "forward", "timing_scope": SCOPE,
        **banner, **memory, "samples": samples, "reference_boxes": 16,
        "minimum_matched_iou": minimum_iou,
        "planned_tensor_bytes": sum(converted["activation_arenas_bytes"]),
    }
    float_input = variant == "fully_accurate"
    record = {
        "network": {
            "name": f"RetinaFace MobileNet {VARIANTS[variant]} forward",
            "variant": variant, "pte": pte_relative, "method": "forward",
            "operation": "Face logits and bounding-box deltas",
            "input_shape": [1, 320, 320, 3],
            "output_shapes": [[1, edge, edge, channels] for edge in (40, 20, 10) for channels in (4, 8)],
            "float_boundary": float_input, "quantization": VARIANTS[variant],
        },
        "benchmark": [{
            "platform": {"os": "RTX5", "os_version": "5.9.1", "cpu": "Cortex-M55",
                         "memory": {"weights": {"type": "MRAM"}, "activations": {"type": "SRAM0"}}},
            "measurements": {
                "time": {
                    "ms": npu_ms, "cycles": median(cycles), "statistic": "median",
                    "min_cycles": min(cycles), "max_cycles": max(cycles), "mean_cycles": mean(cycles),
                    "forward_ms": wall_ms, "forward_timer_hz": banner["timer_hz"],
                    "cycles_samples": cycles, "forward_ticks_samples": ticks,
                },
                "memory": {
                    "model_bytes": len(pte), "input_tensor_bytes": 320 * 320 * 3 * (4 if float_input else 1),
                    "ethos": {"weights_region_bytes": memory["weights_bytes"],
                              "arena_region_bytes": memory["arena_bytes"]},
                    "executorch": {"method_pool_peak_bytes": memory["method_peak_bytes"],
                                   "temp_pool_peak_bytes": memory["temp_peak_bytes"]},
                },
            },
            "run": {
                "recorded_at": recorded_at, "target": "DevKit-E8@Benchmark",
                "context": "retinaface_mobilenet.Release+DevKit-E8", "device": "AE822FA0E5597LS0",
                "core": "M55_HP", "npu": "Ethos-U85", "macs": 256, "compiler": "AC6@6.24.0",
                "optimize": "-O3 -ffast-math", "build_job": build_job, "execution_job": execution_job,
                "cpu_clock_mhz": banner["cpu_hz"] / 1e6, "npu_clock_mhz": banner["npu_hz"] / 1e6,
                "warmup": 1, "samples": len(samples), "pmu_overflow": 0,
                "pmu_cross_check": "PMCCNTR equals PMEVCNTR0 on every forward",
                "npu_invocations_per_forward": 1, "test_result": "PASS",
                "firmware_sha256": firmware_hash, "model_sha256": pte_hash,
                "input": "First dense-picture RGB565 SDS frame, expanded to centered BGR",
                "timing_scope": SCOPE, "measurement_source": artifact,
            },
            "estimates": vela_estimate(variant, converted),
        }],
    }
    benchmark = MODEL / "benchmark.yml"
    document = yaml.safe_load(benchmark.read_text(encoding="utf-8")) if benchmark.exists() else {
        "benchmarks": {"networks": []}
    }
    networks = document["benchmarks"]["networks"]
    networks[:] = [entry for entry in networks if entry["network"].get("pte") != pte_relative
                  or entry["network"].get("method") != "forward"]
    networks.append(record)
    errors = list(validation_errors(document, validator()))
    if errors:
        raise ValueError("\n".join(errors))
    (MODEL / artifact).write_text(json.dumps(capture_evidence, indent=2) + "\n", encoding="utf-8")
    benchmark.write_text(yaml.safe_dump(document, sort_keys=False), encoding="utf-8")
    print(f"{variant}: {wall_ms:.3f} ms wall, {npu_ms:.3f} ms Ethos, "
          f"16/16 FP32 boxes matched, minimum IoU {minimum_iou:.4f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=VARIANTS)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--firmware", type=Path, required=True)
    parser.add_argument("--build-job", required=True)
    parser.add_argument("--execution-job", required=True)
    args = parser.parse_args()
    record(args.variant, args.capture, args.firmware, args.build_job, args.execution_job)


if __name__ == "__main__":
    main()
