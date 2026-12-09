# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Validate CMSIS debugger samples and update the RetinaFace benchmark records."""

import argparse
import csv
from hashlib import sha256
from importlib.metadata import version
import json
import math
from pathlib import Path
from statistics import mean, median
import sys
import zlib

import yaml

MODEL = Path(__file__).resolve().parent
PROJECT = MODEL.parent
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from validate_benchmarks import validation_errors, validator
from validate_networks import load_network

QUANTIZATION = {"fully_quantized": "A8W8 per channel", "lower_accuracy": "A8W4 per channel"}
INT8_ARTIFACT = "lower_accuracy_int8"
INPUT_SHAPE = [1, 320, 320, 3]
OUTPUT_SHAPES = [[1, edge, edge, channels] for edge in (10, 20, 40) for channels in (4, 8)]
TARGET = "DevKit-E8@RetinaFace_Benchmark"
CONTEXT = "retinaface.Release+DevKit-E8"
FIXTURE = "Exact RGB565 SDS frame 0, a 320×320 image with 16 portrait tiles, expanded to FP32 RGB."
INT8_FIXTURE = "Exact RGB565 SDS frame 0, a 320×320 image with 16 portrait tiles, converted directly to INT8 RGB."
SCOPE = ("One loaded ExecuTorch forward call through return. Includes delegate and CPU operators. "
         "Excludes startup, input preparation, tensor argument construction and output checks. "
         "Ethos PMU time is included in wall time.")


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def save_entry(entry, capture, evidence_relative):
    file = MODEL / "benchmark.yml"
    document = yaml.safe_load(file.read_text(encoding="utf-8")) if file.exists() else {"benchmarks": {"networks": []}}
    networks = document["benchmarks"]["networks"]
    network = entry["network"]
    for index, previous in enumerate(networks):
        if previous["network"]["name"] == network["name"] and previous["network"]["variant"] == network["variant"]:
            networks[index] = entry
            break
    else:
        networks.append(entry)
    errors = list(validation_errors(document, validator()))
    if errors:
        raise ValueError("\n".join(errors))
    (MODEL / evidence_relative).write_text(json.dumps(capture, indent=2) + "\n", encoding="utf-8", newline="\n")
    file.write_text(yaml.safe_dump(document, sort_keys=False, allow_unicode=True), encoding="utf-8", newline="\n")


def verify_pte(artifact, capture):
    relative = f"ai_layer/{artifact}/model.pte"
    pte = (PROJECT / relative).read_bytes()
    pte_hash = sha256(pte).hexdigest()
    evidence = "fully_quantized_pte" if artifact == "fully_quantized" else artifact
    published = json.loads((MODEL / f"evidence/{evidence}.json").read_text(encoding="utf-8"))
    if not capture["model_verified"] or capture["model_crc32"] != zlib.crc32(pte) or published["pte_sha256"] != pte_hash:
        raise ValueError("Board readback CRC and published PTE identity must agree")
    return relative, pte, pte_hash, published


def vela_estimates(artifact, pte_sha256):
    summary = Path(f"evidence/vela_{artifact}.csv")
    with (MODEL / summary).open(newline="", encoding="utf-8") as file:
        estimate = next(csv.DictReader(file))
    config = {**load_network(MODEL / "network.yml")["vela"],
              "system_config": estimate["system_config"], "memory_mode": estimate["memory_mode"]}
    duration = float(estimate["inference_time"])
    bandwidth = {}
    for key, memory, area in (("sram", "SRAM0", "sram"), ("weights", "OSPI1", "dram")):
        total = int(estimate[f"{area}_total_bytes"])
        bandwidth[key] = {"memory": memory, "vela_memory_area": area,
                          "total_bytes_per_inference": total // int(estimate["batch_size"]),
                          "average_bytes_per_second": total / duration,
                          "design_peak_bytes_per_second": float(estimate[f"{area}_bandwidth"]) * 2**30}
    return {"vela": {**config, "version": version("ethos-u-vela"),
                     "accelerator_config": estimate["accelerator_configuration"],
                     "model_sha256": pte_sha256, "ini_sha256": digest(PROJECT / config["ini"]),
                     "summary": summary.as_posix(), "cycles": int(estimate["cycles_total"]),
                     "time_ms": 1000 * duration, "bandwidth": bandwidth}}


def record(variant, capture, firmware, *, int8_input=False):
    samples = capture["samples"]
    if capture["status"] != 0 or capture["completed"] != 5 or len(samples) != 5:
        raise ValueError("Expected five complete RetinaFace benchmark samples")
    cycles = [sample["cycles"] for sample in samples]
    ticks = [sample["ticks"] for sample in samples]
    if not all(sample["delegates"] == 1 and sample["cycles"] == sample["active_cycles"] > 0
               and sample["overflow"] == 0 and sample["ticks"] > 0 for sample in samples):
        raise ValueError("PMU and wall timer cross-check failed")
    if not all(sample["boxes"] == 16 and 0.80 <= sample["min_iou"] <= 1 for sample in samples):
        raise ValueError("Board outputs do not match the FP32 fixture boxes")

    artifact = INT8_ARTIFACT if int8_input else variant
    pte_relative, pte, pte_hash, published = verify_pte(artifact, capture)
    model_address = capture.get("model_address", 0xc0000000)
    if not (0xc0000000 <= model_address <= capture["weights_address"] and capture["weights_bytes"] > 0
            and capture["weights_address"] + capture["weights_bytes"] <= model_address + len(pte)
            <= 0xc4000000):
        raise ValueError("Delegate weights must be in the programmed OSPI PTE")
    scratch = published.get("scratch_bytes", published.get("vela_estimate", {}).get("scratch_bytes"))
    if not 0x02000000 <= capture["arena_address"] < 0x02400000 or capture["arena_bytes"] != scratch:
        raise ValueError("Delegate scratch must match the published footprint in SRAM0")

    timer_hz, npu_hz = capture["timer_hz"], capture["npu_hz"]
    if min(timer_hz, npu_hz, capture["cpu_hz"], capture["ospi_hz"]) <= 0:
        raise ValueError("Expected positive observed clock frequencies")
    median_ms = 1000 * median(cycles) / npu_hz
    wall_ms = 1000 * median(ticks) / timer_hz
    if not math.isfinite(wall_ms) or median_ms > wall_ms:
        raise ValueError("Delegate time must fit inside the measured wall time")

    label = " INT8 input" if int8_input else ""
    evidence_relative = f"evidence/board_{artifact}.json"
    network = {"name": f"RetinaFace {QUANTIZATION[variant]}{label} forward", "variant": variant,
               "pte": pte_relative, "method": "forward", "operation": "Face logits and bounding-box deltas",
               "input_shape": INPUT_SHAPE, "output_shapes": OUTPUT_SHAPES, "float_boundary": not int8_input,
               "quantization": QUANTIZATION[variant] + label}
    phase = {
        "platform": {"os": "RTX5", "os_version": "5.9.1", "cpu": "Cortex-M55",
                     "memory": {"weights": {"type": "OSPI1", "clock_mhz": capture["ospi_hz"] / 1e6},
                                "activations": {"type": "SRAM0 and SRAM1"}}},
        "measurements": {
            "time": {"ms": median_ms, "cycles": median(cycles), "statistic": "median",
                     "min_cycles": min(cycles), "max_cycles": max(cycles), "mean_cycles": mean(cycles),
                     "forward_ms": wall_ms, "forward_timer_hz": timer_hz,
                     "cycles_samples": cycles, "forward_ticks_samples": ticks},
            "memory": {"model_bytes": len(pte), "input_tensor_bytes": math.prod(INPUT_SHAPE) * (1 if int8_input else 4),
                       "ethos": {"weights_region_bytes": capture["weights_bytes"],
                                 "arena_region_bytes": capture["arena_bytes"]},
                       "executorch": {"method_pool_peak_bytes": capture["method_peak_bytes"],
                                      "temp_pool_peak_bytes": capture["temp_peak_bytes"]}},
        },
        "run": {"recorded_at": capture["recorded_at"], "target": TARGET, "context": CONTEXT,
                "device": "AE822FA0E5597LS0", "core": "M55_HP", "npu": "Ethos-U85", "macs": 256,
                "compiler": capture["compiler"], "optimize": "-O3 -ffast-math", "build_job": capture["build_job"],
                "execution_job": capture["execution_job"], "cpu_clock_mhz": capture["cpu_hz"] / 1e6,
                "npu_clock_mhz": npu_hz / 1e6, "warmup": 1, "samples": len(samples),
                "pmu_cross_check": "PMCCNTR equals PMEVCNTR0 (NPU_ACTIVE) on all five calls",
                "pmu_overflow": 0, "npu_invocations_per_forward": 1, "test_result": "PASS",
                "firmware_sha256": digest(firmware), "model_sha256": pte_hash,
                "input": INT8_FIXTURE if int8_input else FIXTURE,
                "timing_scope": SCOPE, "measurement_source": evidence_relative},
        "estimates": vela_estimates(artifact, pte_hash),
    }
    arena_sizes = published.get("activation_arena_bytes") or published["activation_arenas_bytes"]
    capture.update(variant=variant, pte=pte_relative, method="forward", pte_sha256=pte_hash,
                   firmware_sha256=digest(firmware), fixture_sha256=digest(PROJECT / "benchmark_fixture.hpp"),
                   scope=SCOPE, minimum_matched_iou=min(sample["min_iou"] for sample in samples),
                   compiled_planned_tensor_bytes=sum(arena_sizes))
    save_entry({"network": network, "benchmark": [phase]}, capture, evidence_relative)
    print(f"{artifact} forward: {wall_ms:.3f} ms wall, {median_ms:.3f} ms Ethos, "
          f"16 FP32 boxes matched, minimum IoU {capture['minimum_matched_iou']:.4f}")


def record_demo(variant, workload, capture, firmware, *, int8_input=False):
    mode, target, context, input_description = {
        "sds": ("SDS", "DevKit-E8@RetinaFace_Demo", "retinaface.ReleaseDemo+DevKit-E8",
                "320×320 RGB565 SDS dense portrait sequence"),
        "camera": ("camera", "DevKit-E8@RetinaFace_Camera", "retinaface.ReleaseRetinaFaceCamera+DevKit-E8",
                   "Live 640×480 RGB565 sensor, letterboxed to 320×320"),
    }[workload]
    artifact = INT8_ARTIFACT if int8_input else variant
    pte_relative, _, pte_hash, _ = verify_pte(artifact, capture)
    stats = capture["stats"]
    presented = stats["presented"]
    elapsed_ticks = (stats["last_present_tick"] - stats["first_capture_tick"]) & 0xffffffff
    if not (0 < presented <= stats["inferred"] <= stats["captured"] and elapsed_ticks and stats["tick_hz"] > 0
            and stats["pipeline_status"] == 0):
        raise ValueError("Expected a successful end-to-end display run")
    if workload == "sds":
        expected = capture["expected_frames"]
        if (presented != expected or stats["inferred"] != expected or stats["captured"] != expected
                or stats["dropped"] or stats["last_timeslot"] != (expected - 1) * 100):
            raise ValueError("Expected every SDS frame through the final fixture timeslot")
        if stats["last_faces"] < 15 or stats["max_faces"] != 16:
            raise ValueError("Expected the dense fixture's 15 to 16 detections on the final image")
    full_frame = workload == "sds" and capture.get("sds_record_bytes") == 320 * 320 * 2
    if full_frame:
        input_description += ", one full image per SDS record"
    duration = elapsed_ticks / stats["tick_hz"]
    ms_per_frame = 1000 * duration / presented
    scope = (f"From the first {mode} capture request through the last completed LCD frame release. "
             "Includes input wait and capture, RGB conversion, inference, box decoding, LCD rendering and release. "
             "Excludes model load and firmware startup. Reports session duration divided by presented frames.")
    label = " INT8 input" if int8_input else ""
    suffix = "_full_frame" if full_frame else ""
    evidence_relative = f"evidence/board_{artifact}_{workload}{suffix}.json"
    input_label = " full-frame records" if full_frame else ""
    network = {"name": f"RetinaFace {mode}{label}{input_label} LCD end-to-end", "variant": variant,
               "operation": "Capture, detect faces and display the picture and rectangles on the LCD",
               "input_shape": [320, 320] if workload == "sds" else [480, 640],
               "output_shape": [480, 800], "quantization": QUANTIZATION[variant] + label}
    phase = {"platform": {"os": "RTX5", "os_version": "5.9.1", "cpu": "Cortex-M55",
                         "memory": {"weights": {"type": "OSPI1", "clock_mhz": capture["ospi_hz"] / 1e6},
                                    "activations": {"type": "SRAM0 and SRAM1"}}},
             "measurements": {"time": {"ms": ms_per_frame, "statistic": "mean"}},
             "run": {"recorded_at": capture["recorded_at"], "context": context, "target": target,
                     "device": "AE822FA0E5597LS0", "core": "M55_HP", "npu": "Ethos-U85", "macs": 256,
                     "compiler": capture["compiler"], "optimize": "-O3 -ffast-math",
                     "build_job": capture["build_job"], "execution_job": capture["execution_job"],
                     "samples": presented, "test_result": "PASS", "firmware_sha256": digest(firmware),
                     "model_sha256": pte_hash, "input": input_description, "timing_scope": scope,
                     "measurement_source": evidence_relative}}
    capture.update(variant=variant, pte=pte_relative, pte_sha256=pte_hash, firmware_sha256=digest(firmware),
                   scope=scope, wall_ms_per_frame=ms_per_frame, presented_fps=presented / duration)
    save_entry({"network": network, "benchmark": [phase]}, capture, evidence_relative)
    print(f"{artifact} {mode}: {presented} frames in {duration:.3f} s, {presented / duration:.3f} FPS")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=QUANTIZATION)
    parser.add_argument("capture", type=Path, help="Structured capture from the completed CMSIS debug run")
    parser.add_argument("--firmware", type=Path, required=True, help="ELF that was loaded for the run")
    parser.add_argument("--workload", choices=("forward", "sds", "camera"), default="forward")
    parser.add_argument("--int8-input", action="store_true", help="Use the A8W4 PTE with an INT8 input")
    args = parser.parse_args()
    if args.int8_input and args.variant != "lower_accuracy":
        parser.error("--int8-input requires lower_accuracy")
    capture = json.loads(args.capture.read_text(encoding="utf-8-sig"))
    if args.workload == "forward":
        record(args.variant, capture, args.firmware, int8_input=args.int8_input)
    else:
        record_demo(args.variant, args.workload, capture, args.firmware, int8_input=args.int8_input)


if __name__ == "__main__":
    main()
