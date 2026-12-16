#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Calibrate, export and lower RetinaFace MobileNet for the DevKit-E8."""

import argparse
from copy import deepcopy
from csv import DictReader
from importlib.metadata import version
import json
from pathlib import Path
import struct
import sys
import tempfile

import numpy as np
from PIL import Image, ImageEnhance, ImageOps
import torch

from model import BGR_MEANS, CHECKPOINT_SHA256, INPUT_SHAPE, PRIOR_SIZES, STRIDES
from model import fold_batch_norm, load_checkpoint

MODEL_DIR = Path(__file__).resolve().parent
PROJECT = MODEL_DIR.parent
ROOT = PROJECT.parents[1]
WORK = ROOT / ".flow/retinaface_mobilenet"
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import export_model
from project_config import selected_project
from quantized_model import compile_spec, save_quantized_program, sha256

VARIANTS = ("fully_quantized", "fully_accurate", "lower_accuracy")
SCORE_THRESHOLD = 0.6
NMS_THRESHOLD = 0.4


def image_tensor(image):
    """Match the upstream training channel order and mean subtraction."""
    side = INPUT_SHAPE[1]
    square = ImageOps.pad(image.convert("RGB"), (side, side), Image.Resampling.BILINEAR)
    centered = np.asarray(square, dtype=np.float32)[..., ::-1] - np.asarray(BGR_MEANS, dtype=np.float32)
    return torch.from_numpy(centered).unsqueeze(0)


def sds_frames(path, count):
    """Read recorded complete RGB565 frames using the SDS record length."""
    edge = INPUT_SHAPE[1]
    with path.open("rb") as stream:
        for index in range(count):
            header = stream.read(8)
            if not header:
                break
            _, length = struct.unpack("<II", header)
            if length != 2 * edge * edge:
                raise ValueError(f"Expected whole {edge}×{edge} RGB565 frames in {path}")
            pixels = np.frombuffer(stream.read(length), dtype="<u2").reshape(edge, edge)
            red, green, blue = pixels >> 11, (pixels >> 5) & 63, pixels & 31
            rgb = np.stack(((red << 3) | (red >> 2), (green << 2) | (green >> 4),
                            (blue << 3) | (blue >> 2)), axis=-1).astype(np.uint8)
            yield f"sds_{index}", image_tensor(Image.fromarray(rgb))


def calibration_samples(portrait_path, sds_path):
    with Image.open(portrait_path) as source:
        portrait = source.convert("RGB")
    calibration = [
        ("portrait", portrait),
        ("portrait_mirror", ImageOps.mirror(portrait)),
        ("portrait_dim", ImageEnhance.Brightness(portrait).enhance(0.65)),
        ("portrait_bright", ImageEnhance.Brightness(portrait).enhance(1.3)),
        ("portrait_crop", portrait.crop((108, 36, 288, 216))),
    ]
    holdout = [("portrait_inner", image_tensor(portrait.crop((87, 25, 359, 297)))),
               ("black", image_tensor(Image.new("RGB", (320, 320))))]
    if sds_path is not None:
        holdout.extend(sds_frames(sds_path, 8))
    return [(name, image_tensor(image)) for name, image in calibration], holdout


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
    for _, frame in calibration:
        prepared(frame)
    quantized = convert_pt2e(prepared, fold_quantize=True)
    return quantized, torch.export.export(quantized, example)


def box_iou(box, others):
    # RetinaFace upstream NMS treats pixel intervals as inclusive.
    start = np.maximum(box[:2], others[:, :2])
    end = np.minimum(box[2:4], others[:, 2:4])
    intersection = np.maximum(0, end - start + 1).prod(axis=1)
    return intersection / ((box[2:4] - box[:2] + 1).prod()
                           + (others[:, 2:4] - others[:, :2] + 1).prod(axis=1) - intersection)


def detections(outputs):
    """Decode upstream cardinal anchors, variances and face score convention."""
    proposals = []
    for level, (stride, sizes) in enumerate(zip(STRIDES, PRIOR_SIZES, strict=True)):
        logits, deltas = outputs[2 * level:2 * level + 2]
        scores = logits.reshape(*logits.shape[:3], 2, 2).softmax(-1)[0, ..., 1].numpy()
        y, x, anchor = np.nonzero(scores >= SCORE_THRESHOLD)
        offsets = deltas.reshape(1, *scores.shape, 4)[0, y, x, anchor].numpy()
        size = np.asarray(sizes, dtype=np.float32)[anchor, None]
        center = (np.column_stack((x, y)) + 0.5) * stride + offsets[:, :2] * size * 0.1
        half = np.exp(offsets[:, 2:] * 0.2) * size * 0.5
        proposals.append(np.column_stack((center - half, center + half, scores[y, x, anchor])))
    boxes = np.concatenate(proposals)
    order = np.argsort(-boxes[:, 4], kind="stable")
    keep = []
    while order.size:
        best = order[0]
        keep.append(best)
        pending = order[1:]
        order = pending[box_iou(boxes[best], boxes[pending]) <= NMS_THRESHOLD]
    return boxes[keep]


def accuracy(reference, candidate):
    expected, actual = detections(reference), detections(candidate)
    remaining = actual.copy()
    matched = []
    for box in expected:
        if not len(remaining):
            break
        overlaps = box_iou(box, remaining)
        best = overlaps.argmax()
        if overlaps[best] >= 0.5:
            matched.append(float(overlaps[best]))
            remaining = np.delete(remaining, best, axis=0)
    return {
        "reference_boxes": len(expected),
        "quantized_boxes": len(actual),
        "matched_at_iou_0_5": len(matched),
        "min_matched_iou": min(matched, default=None),
        "max_logit_abs_error": max(float((a - b).abs().max())
                                   for a, b in zip(reference[::2], candidate[::2], strict=True)),
        "max_box_delta_abs_error": max(float((a - b).abs().max())
                                       for a, b in zip(reference[1::2], candidate[1::2], strict=True)),
    }


def lower(program, spec, network, evidence_dir):
    from executorch.exir._serialize._program import deserialize_pte_binary

    vela_dir = evidence_dir / "vela"
    vela_dir.mkdir(parents=True, exist_ok=True)
    tempfile.tempdir = str(evidence_dir)
    spec.dump_intermediate_artifacts_to(str(vela_dir))
    pte, delegates = export_model(
        program, spec, alloc_graph_input=network["alloc_graph_input"],
        quantized_inputs=network.get("quantized_inputs", ()),
    )
    artifact = PROJECT / network["pte"]
    artifact.parent.mkdir(parents=True, exist_ok=True)
    artifact.write_bytes(pte)
    plan = deserialize_pte_binary(pte).program.execution_plan
    forward = next(method for method in plan if method.name == "forward")
    report = {
        "pte": network["pte"],
        "methods": [method.name for method in plan if method.inputs],
        "pte_bytes": len(pte),
        "pte_sha256": sha256(artifact),
        "delegates": delegates,
        "activation_arenas_bytes": forward.non_const_buffer_sizes[1:],
        "cpu_operators": [op.name for op in forward.operators],
    }
    if network.get("quantized_inputs"):
        prefix = "forward_input0_"
        qparams = {}
        for method in plan:
            if method.name.startswith(prefix):
                value = method.values[method.outputs[0]].val
                qparams[method.name.removeprefix(prefix)] = (
                    value.double_val if hasattr(value, "double_val") else value.int_val
                )
        report["int8_input"] = qparams
    if delegates == 1:
        output_dir = vela_dir / "output"
        (summary,) = output_dir.glob("out_summary_*.csv")
        with summary.open(encoding="utf-8", newline="") as stream:
            metrics = next(DictReader(stream))
        with np.load(output_dir / "out_vela.npz") as arrays:
            report["vela_estimate"] = {
                "macs": int(metrics["nn_macs"]),
                "milliseconds": 1000 * float(metrics["inference_time"]),
                "scratch_bytes": int(arrays["scratch_shape"][0]),
                "packed_weights_bytes": arrays["weight_data"].nbytes,
            }
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project")
    parser.add_argument("--solution", type=Path, default=PROJECT / "retinaface_mobilenet.csolution.yml")
    parser.add_argument("--weights", type=Path, default=WORK / "assets/mobilenet0.25_Final.pth")
    parser.add_argument("--portrait", type=Path, default=PROJECT / "test_data/astronaut.png")
    parser.add_argument("--sds", type=Path)
    parser.add_argument("--variant", choices=VARIANTS)
    parser.add_argument("--lower", action="store_true")
    args = parser.parse_args()
    solution, _, project, _, active = selected_project(args.solution, args.project or PROJECT.name)
    if project.parent != PROJECT:
        parser.error("Select the RetinaFace MobileNet project")

    variant = args.variant or active["variant"]
    network = {
        **active,
        "variant": variant,
        "graph": f"model/generated/{variant}/model.pt2",
        "safetensors": f"model/generated/{variant}/model.safetensors",
        "pte": f"ai_layer/{variant}/model.pte",
    }
    if variant == "fully_accurate":
        network.pop("quantized_inputs", None)
    else:
        network["quantized_inputs"] = [0]

    torch.set_num_threads(4)
    spec = compile_spec(solution)
    with torch.no_grad():
        calibration, holdout = calibration_samples(args.portrait, args.sds)
        reference = load_checkpoint(args.weights)
        folded = fold_batch_norm(deepcopy(reference))
        frame = calibration[0][1]
        torch.testing.assert_close(folded(frame), reference(frame), rtol=2e-5, atol=2e-5)
        quantized, program = quantize(folded, calibration, spec, variant)
        save_quantized_program(program, spec.target, PROJECT, network)
        report = {
            "variant": variant,
            "weights_sha256": CHECKPOINT_SHA256,
            "vela_version": version("ethos-u-vela"),
            "calibration": [name for name, _ in calibration],
            "score_threshold": SCORE_THRESHOLD,
            "nms_threshold": NMS_THRESHOLD,
            "holdout": {name: accuracy(reference(frame), quantized(frame)) for name, frame in holdout},
        }
        if args.lower:
            report.update(lower(program, spec, network, WORK / "exports" / variant))
    evidence = MODEL_DIR / "evidence"
    evidence.mkdir(exist_ok=True)
    (evidence / f"{variant}.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
