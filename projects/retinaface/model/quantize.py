#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Export fixed-shape Serengil RetinaFace and optionally lower it for Ethos-U85."""

import argparse
from collections import Counter
from copy import deepcopy
from csv import DictReader
import json
from pathlib import Path
import sys
import tempfile

import numpy as np
from PIL import Image, ImageOps
import torch

from assets import DEFAULT_ASSETS, verify
from model import INPUT_SHAPE, STRIDES, fold_batch_norm, load_checkpoint

MODEL_DIR = Path(__file__).resolve().parent
PROJECT = MODEL_DIR.parent
ROOT = PROJECT.parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import export_model
from project_config import selected_project
from quantized_model import compile_spec, save_quantized_program

VARIANTS = ("fully_accurate", "fully_quantized", "lower_accuracy")
NPU = {"mlops": {"npu": {"type": "Ethos-U85", "macs": 256}}}
VELA = {"ini": "../../.cmsis/ensemble_vela.ini", "system_config": "Ethos_U85_SRAM_OSPI",
        "memory_mode": "Shared_Sram"}


def image_tensor(image):
    edge = INPUT_SHAPE[1]
    square = ImageOps.pad(image.convert("RGB"), (edge, edge), Image.Resampling.BILINEAR)
    return torch.from_numpy(np.array(square, dtype=np.float32)).unsqueeze(0)


def samples(directory):
    images = []
    for name in ("couple.jpg", "img11.jpg", "img3.jpg"):
        path = directory / name
        verify(path, name)
        with Image.open(path) as source:
            images.append((path.stem, source.convert("RGB")))
    (holdout_name, holdout_image), *calibration = images
    return ([(name, image_tensor(source)) for name, source in calibration]
            + [(name + "_mirror", image_tensor(ImageOps.mirror(source))) for name, source in calibration],
            [(holdout_name, image_tensor(holdout_image))])


def dense_samples():
    sys.path.insert(0, str(PROJECT / "test_data"))
    from sds_demo import patterns

    dense = []
    for index, raster in enumerate(patterns()):
        pixels = np.frombuffer(raster, dtype="<u2").reshape(INPUT_SHAPE[1:3])
        red = pixels >> 11
        green = (pixels >> 5) & 63
        blue = pixels & 31
        rgb = np.stack(((red << 3) | (red >> 2), (green << 2) | (green >> 4),
                        (blue << 3) | (blue >> 2)), axis=-1)
        dense.append((f"sds_{index}", torch.from_numpy(rgb.astype(np.float32)).unsqueeze(0)))
    return dense


def quantization_config(variant):
    from executorch.backends.arm.quantizer.arm_quantizer import (
        get_symmetric_a16w8_quantization_config,
        get_symmetric_a8w4_quantization_config,
        get_symmetric_quantization_config,
    )

    if variant == "fully_accurate":
        return get_symmetric_a16w8_quantization_config()
    if variant == "lower_accuracy":
        return get_symmetric_a8w4_quantization_config(is_qat=False)
    return get_symmetric_quantization_config(is_per_channel=True)


def quantize(model, calibration, spec, variant):
    from executorch.backends.arm.quantizer import EthosUQuantizer
    from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

    example = (calibration[0][1],)
    exported = torch.export.export(model, example).module(check_guards=False)
    quantizer = EthosUQuantizer(spec).set_global(quantization_config(variant))
    prepared = prepare_pt2e(exported, quantizer)
    for name, frame in calibration:
        prepared(frame)
        print(f"Calibrated {name}", flush=True)
    quantized = convert_pt2e(prepared, fold_quantize=True)
    program = torch.export.export(quantized, example)
    trim_unused_state(program)
    return quantized, program


def trim_unused_state(program):
    # PT2E leaves the original float Conv2d parameters attached to the module
    # after folding quantized weights. Only referenced state belongs in the cache.
    from torch.export.graph_signature import InputKind

    graph = program.graph
    graph.eliminate_dead_code()
    signature = program.graph_signature
    placeholders = [node for node in graph.nodes if node.op == "placeholder"]
    kept = []
    for node, spec in zip(placeholders, signature.input_specs, strict=True):
        if not node.users and spec.kind in (InputKind.PARAMETER, InputKind.BUFFER,
                                              InputKind.CONSTANT_TENSOR):
            graph.erase_node(node)
        else:
            kept.append(spec)
    signature.input_specs[:] = kept
    used = set(signature.parameters) | set(signature.buffers)
    for key in list(program.state_dict.keys() - used):
        del program.state_dict[key]
    graph.lint()
    program.graph_module.recompile()
    program.validate()


def face_probability(logits):
    return torch.sigmoid(logits[..., 2:] - logits[..., :2])


def box_iou(box, other):
    lower = np.maximum(box[:2], other[:, :2])
    upper = np.minimum(box[2:4], other[:, 2:4])
    intersection = np.maximum(0, upper - lower + 1).prod(axis=-1)
    area_box = (box[2:4] - box[:2] + 1).prod()
    area_other = (other[:, 2:4] - other[:, :2] + 1).prod(axis=-1)
    return intersection / (area_box + area_other - intersection)


def detections(outputs):
    candidates = []
    for index, (stride, widths) in enumerate(zip(STRIDES, ((512, 256), (128, 64), (32, 16)))):
        width = np.asarray(widths)
        scores = face_probability(outputs[2 * index])[0].numpy()
        y, x, anchors = np.nonzero(scores >= 0.9)
        side = width[anchors, None]
        deltas = outputs[2 * index + 1][0].numpy().reshape(*scores.shape, 4)[y, x, anchors]
        center = np.column_stack((x, y)) * stride + 7.5 + deltas[:, :2] * side
        radius = np.maximum(0, (np.exp(deltas[:, 2:]) * side - 1.0) / 2.0)
        edges = np.column_stack((center - radius, center + radius)).clip(0, INPUT_SHAPE[1] - 1)
        candidates.append(np.column_stack((edges, scores[y, x, anchors])))
    candidates = np.concatenate(candidates)
    pending = np.argsort(-candidates[:, 4], kind="stable")
    keep = []
    while pending.size:
        index = pending[0]
        keep.append(index)
        rest = pending[1:]
        pending = rest[box_iou(candidates[index], candidates[rest]) < 0.4]
    return candidates[keep]


def detection_agreement(reference, candidate):
    expected = detections(reference)
    actual = detections(candidate)
    available = actual.copy()
    overlaps = []
    for box in expected:
        if not len(available):
            break
        iou = box_iou(box, available)
        match = iou.argmax()
        if iou[match] >= 0.5:
            overlaps.append(iou[match])
            available = np.delete(available, match, axis=0)
    return {"reference_boxes": len(expected), "quantized_boxes": len(actual),
            "matched_boxes_at_iou_0_5": len(overlaps),
            "matched_min_iou": min(overlaps) if overlaps else None,
            "matched_mean_iou": float(np.mean(overlaps)) if overlaps else None}


def errors(reference, candidate):
    result = {}
    for index, stride in enumerate(STRIDES):
        start = index * 2
        prob = face_probability(reference[start])
        prob_delta = face_probability(candidate[start]) - prob
        box_delta = candidate[start + 1] - reference[start + 1]
        foreground = prob >= 0.9
        foreground_box_delta = box_delta.reshape(*prob.shape, 4)[foreground]
        result[str(stride)] = {
            "probability_max_abs_error": float(prob_delta.abs().max()),
            "probability_rmse": float(prob_delta.square().mean().sqrt()),
            "box_delta_max_abs_error": float(box_delta.abs().max()),
            "reference_foreground_anchors_at_0_9": int(foreground.sum()),
            "quantized_foreground_anchors_at_0_9": int((face_probability(candidate[start]) >= 0.9).sum()),
            "foreground_box_delta_rmse": (float(foreground_box_delta.square().mean().sqrt())
                                          if foreground_box_delta.numel() else None),
        }
    result["detections"] = detection_agreement(reference, candidate)
    return result


def lower(program, spec, output, report, *, alloc_graph_input=False, quantized_inputs=()):
    from executorch.exir._serialize._program import deserialize_pte_binary

    def inspect(edge):
        graph = edge.exported_program().graph
        report["edge_calls"] = dict(Counter(str(node.target) for node in graph.nodes
                                            if node.op == "call_function"))
        (output / "edge.txt").write_text(str(graph), encoding="utf-8")

    pte, delegates = export_model(program, spec, inspection_callback=inspect,
                                  alloc_graph_input=alloc_graph_input, quantized_inputs=quantized_inputs)
    method = next(method for method in deserialize_pte_binary(pte).program.execution_plan
                  if method.name == "forward")
    report.update({"delegates": delegates, "alloc_graph_input": alloc_graph_input,
                   "activation_arenas_bytes": method.non_const_buffer_sizes[1:],
                   "cpu_ops": [f"{op.name}.{op.overload}" for op in method.operators],
                   "pte_bytes": len(pte)})
    if delegates == 1:
        vela_output = output / "vela/output"
        (summary,) = vela_output.glob("out_summary_*.csv")
        with summary.open(encoding="utf-8", newline="") as stream:
            metrics = next(DictReader(stream))
        with np.load(vela_output / "out_vela.npz") as data:
            report["vela_estimate"] = {
                "macs": int(metrics["nn_macs"]),
                "npu_cycles": int(metrics["cycles_npu"]),
                "total_cycles": int(metrics["cycles_total"]),
                "milliseconds": 1000 * float(metrics["inference_time"]),
                "scratch_bytes": int(data["scratch_shape"][0]),
                "weight_bytes": data["weight_data"].nbytes,
            }
    (output / "model.pte").write_bytes(pte)


def run(args, solution, network, output):
    torch.set_num_threads(args.threads)
    output.mkdir(parents=True, exist_ok=True)
    tempfile.tempdir = str(output)
    spec = compile_spec(solution, PROJECT, network)
    if args.lower:
        intermediates = output / "vela"
        intermediates.mkdir(exist_ok=True)
        spec.dump_intermediate_artifacts_to(str(intermediates))
    weights = args.weights or args.assets / "retinaface.h5"
    weights_hash = verify(weights, f"retinaface{weights.suffix}")
    reference = load_checkpoint(weights)
    model = fold_batch_norm(deepcopy(reference))
    calibration, holdout = samples(args.assets)
    holdout.extend(dense_samples())
    example = calibration[0][1]
    for actual, expected in zip(model(example), reference(example)):
        torch.testing.assert_close(actual, expected, atol=1e-4, rtol=1e-5)
    quantized, program = quantize(model, calibration, spec, network["variant"])
    report = {"variant": network["variant"], "weights_sha256": weights_hash,
              "calibration": [name for name, _ in calibration],
              "holdout": {name: errors(reference(frame), quantized(frame)) for name, frame in holdout}}
    report_path = output / "conversion.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    save_quantized_program(program, spec.target, PROJECT, network)
    if args.lower:
        print("Lowering through ExecuTorch and Vela", flush=True)
        lower(program, spec, output, report, alloc_graph_input=network.get("alloc_graph_input", False),
              quantized_inputs=network.get("quantized_inputs", ()))
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--weights", type=Path)
    parser.add_argument("--assets", type=Path, default=DEFAULT_ASSETS)
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--variant", choices=VARIANTS, default="fully_quantized")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--lower", action="store_true")
    parser.add_argument("--project")
    parser.add_argument("--solution", type=Path)
    args = parser.parse_args()
    output = (args.output or ROOT / ".flow/retinaface/exports" / args.variant).resolve()
    solution = NPU
    network = {"variant": args.variant, "vela": VELA, "model": "model/model.py",
               "quantize": "model/quantize.py", "graph": output / "model.pt2",
               "safetensors": output / "model.safetensors"}
    if args.project:
        if args.solution is None:
            parser.error("--project requires --solution")
        _, solution, project, _, network = selected_project(args.solution, args.project)
        if project.parent != PROJECT:
            parser.error("Select the RetinaFace project")
    with torch.no_grad():
        run(args, solution, network, output)


if __name__ == "__main__":
    main()
