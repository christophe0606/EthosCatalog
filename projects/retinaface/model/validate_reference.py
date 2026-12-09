#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Verify all 9 outputs against Serengil TensorFlow at the fixed input shape."""

import argparse
import json
import os
from pathlib import Path
import sys
from types import ModuleType, SimpleNamespace
from unittest.mock import patch

import numpy as np
import torch

from assets import DEFAULT_ASSETS, SOURCE_COMMIT, verify
from model import STRIDES, load_checkpoint
from quantize import dense_samples, face_probability, samples


def tensorflow_reference(source, weights):
    os.environ["TF_USE_LEGACY_KERAS"] = "1"
    import tensorflow as tf

    tf.config.threading.set_intra_op_parallelism_threads(4)
    tf.config.threading.set_inter_op_parallelism_threads(2)
    verify(source, "retinaface_model.py")
    # Route the unmodified reference loader to a local HDF5 file.
    commons = ModuleType("retinaface.commons")
    commons.weight_utils = SimpleNamespace(download_weights_if_necessary=lambda **_: str(weights))
    upstream = ModuleType("reference_retinaface")
    with patch.dict(sys.modules, {"retinaface.commons": commons}):
        exec(compile(source.read_bytes(), str(source), "exec"), upstream.__dict__)
    return upstream.build_model()


def compare(reference, converted, inputs):
    report = {}
    for name, image in inputs:
        expected = reference(image.numpy(), training=False)
        actual = converted(image)
        record = {}
        for index, stride in enumerate(STRIDES):
            offset = index * 3
            candidate = actual[offset:offset + 3]
            logits = candidate[0]
            probs = torch.cat((torch.sigmoid(logits[..., :2] - logits[..., 2:]),
                               face_probability(logits)), dim=-1)
            for field, source, port in zip(("probability", "box_deltas", "landmark_deltas"),
                                            expected[offset:offset + 3], (probs, *candidate[1:])):
                source = source.numpy()
                port = port.numpy()
                np.testing.assert_allclose(port, source, atol=1e-4, rtol=1e-5)
                record[f"{stride}_{field}_max_abs_error"] = float(np.abs(port - source).max())
        report[name] = record
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=DEFAULT_ASSETS)
    parser.add_argument("--pytorch-weights", type=Path)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    weights = args.assets / "retinaface.h5"
    verify(weights, "retinaface.h5")
    torch.set_num_threads(4)
    with torch.no_grad():
        model = load_checkpoint(weights, landmarks=True)
        equality = None
        if args.pytorch_weights:
            verify(args.pytorch_weights, "retinaface.pth")
            original = load_checkpoint(args.pytorch_weights, landmarks=True)
            for key, tensor in model.state_dict().items():
                torch.testing.assert_close(tensor, original.state_dict()[key], atol=0, rtol=0)
            equality = len(model.state_dict())
            del original
        tf_model = tensorflow_reference(args.assets / "retinaface_model.py", weights)
        calibration, holdout = samples(args.assets)
        result = compare(tf_model, model, calibration + holdout + dense_samples()[::4])
    report = {"source_commit": SOURCE_COMMIT, "identical_pytorch_checkpoint_tensors": equality,
              "inputs": result}
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"TensorFlow parity passed on {len(result)} images")


if __name__ == "__main__":
    main()
