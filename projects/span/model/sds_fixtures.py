# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare SPAN holdout images for SDS replay and score a captured RGB stream."""

import argparse
from itertools import islice
import json
import math
from pathlib import Path
from struct import Struct

import numpy as np

from model import INPUT_EDGES
from quantize import fixture_inputs


HEADER = Struct("<II")
TIMESLOT_MS = 1_000


def records(scale, input_edge):
    for index, (name, low, high) in enumerate(fixture_inputs("holdout", scale, input_edge)):
        rgb_input = low[0].permute(1, 2, 0).mul(255).round().byte().numpy()
        rgb_reference = high[0].permute(1, 2, 0).numpy()
        yield index * TIMESLOT_MS, name, rgb_input, rgb_reference


def prepare(path, frames):
    with path.open("wb") as stream:
        for timeslot, _, rgb, _ in frames:
            payload = rgb.tobytes()
            stream.write(HEADER.pack(timeslot, len(payload)))
            stream.write(payload)


def compare(path, frames):
    results = []
    with path.open("rb") as stream:
        for expected_slot, name, _, reference in frames:
            header = stream.read(HEADER.size)
            if len(header) != HEADER.size:
                raise ValueError(f"{name}: missing or truncated SDS header")
            timeslot, size = HEADER.unpack(header)
            if timeslot != expected_slot or size != reference.size:
                raise ValueError(
                    f"{name}: expected timeslot {expected_slot} and {reference.size} bytes, "
                    f"got timeslot {timeslot} and {size} bytes"
                )
            payload = stream.read(size)
            if len(payload) != size:
                raise ValueError(f"{name}: truncated RGB payload")
            capture = np.frombuffer(payload, dtype=np.uint8).reshape(reference.shape)
            mse = float(np.mean(np.square(capture.astype(np.float64) - reference)))
            results.append({
                "fixture": name,
                "timeslot_ms": timeslot,
                "rgb_mse": mse,
                "rgb_psnr_db": 10 * math.log10(255**2 / mse) if mse else None,
                "exact_match": mse == 0,
            })
        if stream.read(1):
            raise ValueError("Unexpected data after the last SDS record")
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("prepare", "compare"))
    parser.add_argument("path", type=Path, help="SDS replay output or capture input")
    parser.add_argument("--scale", required=True, type=int, choices=INPUT_EDGES)
    parser.add_argument("--input-edge", required=True, type=int, help="input width and height")
    parser.add_argument("--limit", type=int, choices=range(1, 6), help="use this many holdout frames")
    args = parser.parse_args()
    if args.input_edge not in INPUT_EDGES[args.scale]:
        parser.error(f"For scale {args.scale}, use one of {INPUT_EDGES[args.scale]}")
    frames = islice(records(args.scale, args.input_edge), args.limit)
    try:
        if args.action == "prepare":
            prepare(args.path, frames)
        else:
            print(json.dumps(compare(args.path, frames), indent=2))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
