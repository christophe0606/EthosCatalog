# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Verify ModelNova-compatible playback files or an E8 camera recording."""

import argparse
import math
from pathlib import Path
import struct

HEADER = struct.Struct("<II")
SCORES = struct.Struct("<4f")
LABELS = ("PAPER", "ROCK", "SCISSORS", "UNKNOWN")


def records(path, size):
    with path.open("rb") as stream:
        while header := stream.read(HEADER.size):
            if len(header) != HEADER.size:
                raise ValueError(f"{path}: incomplete SDS header")
            timeslot, length = HEADER.unpack(header)
            if length != size:
                raise ValueError(f"{path}: timeslot {timeslot} has {length} bytes, expected {size}")
            payload = stream.read(length)
            if len(payload) != length:
                raise ValueError(f"{path}: incomplete SDS payload at timeslot {timeslot}")
            yield timeslot, payload


def verify_playback(workdir, source, reference=None):
    timeslots = [time for time, _ in records(source, 224 * 224 * 3)]
    if not timeslots:
        raise ValueError("The playback input is empty")
    outputs = []
    for label in (0, 1):
        scores = list(records(workdir / f"ML_Out.{label}.p.sds", 16))
        if [time for time, _ in scores] != timeslots:
            raise ValueError(f"Score timeslots for playback {label} differ from the input")
        outputs.append(scores)
    if outputs[0] != outputs[1]:
        raise ValueError("Enabling flag F changed the primary output")

    for name in ("ML_Result", "ML_RawOutput"):
        if (workdir / f"{name}.0.p.sds").exists():
            raise ValueError(f"Playback without flag F opened {name}")
    results = list(records(workdir / "ML_Result.1.p.sds", 120))
    raw = list(records(workdir / "ML_RawOutput.1.p.sds", 16))
    if [time for time, _ in results] != timeslots or [time for time, _ in raw] != timeslots:
        raise ValueError("Extra output timeslots differ from the input")
    for (time, probabilities), (_, metadata), (_, padded_logits) in zip(outputs[1], results, raw):
        scores = SCORES.unpack(probabilities)
        logits = struct.unpack_from("<4b", padded_logits)
        index = max(range(4), key=logits.__getitem__)
        label = metadata[:100].split(b"\0", 1)[0].decode("ascii")
        if (any(padded_logits[4:]) or any(metadata[102:104]) or any(metadata[108:]) or
                struct.unpack_from("<H", metadata, 100)[0] != index or label != LABELS[index]):
            raise ValueError(f"Incorrect metadata or padding at timeslot {time}")
        confidence = struct.unpack_from("<f", metadata, 104)[0]
        if not math.isclose(confidence, 100 * scores[index], abs_tol=1e-5):
            raise ValueError(f"Confidence does not match the scores at timeslot {time}")
        # Match the PTE's documented output scale independently of MCU softmax.
        terms = [math.exp((value - logits[index]) * 4.433094024658203) for value in logits]
        total = sum(terms)
        if any(not math.isclose(score, term / total, abs_tol=3e-6) for score, term in zip(scores, terms)):
            raise ValueError(f"Scores do not match the raw logits at timeslot {time}")

    maximum_error = None
    if reference:
        expected = list(records(reference, 16))
        if [time for time, _ in expected] != timeslots:
            raise ValueError("Reference timeslots differ from the input")
        maximum_error = max(abs(a - b)
            for (_, actual), (_, target) in zip(outputs[0], expected)
            for a, b in zip(SCORES.unpack(actual), SCORES.unpack(target)))
        if maximum_error > 3e-6:
            raise ValueError(f"Maximum absolute error versus ModelNova is {maximum_error:.6g}")
    print(f"Verified {len(timeslots)} playback frames and flag F; reference error {maximum_error}")


def verify_camera(path):
    count = 0
    previous = None
    for time, _ in records(path, 480 * 640 * 2):
        if previous is not None and not 0 < (time - previous) % (1 << 32) < (1 << 31):
            raise ValueError(f"Camera timeslot {time} does not follow {previous}")
        previous = time
        count += 1
    if not count:
        raise ValueError("The camera recording is empty")
    print(f"Verified {count} frame timestamps and 480 × 640 RGB565 payload sizes through {previous} ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    playback = modes.add_parser("playback")
    playback.add_argument("workdir", type=Path)
    playback.add_argument("input", type=Path)
    playback.add_argument("--reference", type=Path)
    camera = modes.add_parser("camera")
    camera.add_argument("file", type=Path)
    args = parser.parse_args()
    if args.mode == "playback":
        verify_playback(args.workdir, args.input, args.reference)
    else:
        verify_camera(args.file)


if __name__ == "__main__":
    main()
