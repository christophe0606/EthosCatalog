# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate SDS audio fixtures and validate the recorder's capture of 1 - x."""

import argparse
from math import cos, pi
from pathlib import Path
from struct import Struct


RATE = 8000
FREQUENCY = 800
SAMPLES = 80
PERIOD_MS = SAMPLES * 1000 // RATE
RECORDS = RATE // SAMPLES
PCM_SCALE = 1 << 15
DC = round(0.1 * PCM_SCALE)
AMPLITUDE = (PCM_SCALE - 1) - DC
OUTPUT_SCALE = 1 << 14
LABELS = ("sine.0", "triangle.1", "square.2")
HEADER = Struct("<II")
FRAME = Struct(f"<{SAMPLES}h")
DEFAULT_WORKDIR = Path(__file__).resolve().parent / "sds_run"


def fixture_frames():
    """Return one frame per waveform, with integer symmetry around the DC code."""
    cycle = RATE // FREQUENCY
    half_cycle = cycle // 2
    phase = range(half_cycle)
    first_halves = (
        [cos(2 * pi * i / cycle) for i in phase],
        [1 - 4 * i / cycle for i in phase],
        [1] * half_cycle,
    )
    frames = []
    for half in first_halves:
        codes = [round(AMPLITUDE * sample) for sample in half]
        wave = [DC + code for code in codes] + [DC - code for code in codes]
        frames.append(tuple(wave * (SAMPLES // cycle)))
    return frames


def write_fixture(path, samples):
    data = FRAME.pack(*samples)
    with path.open("wb") as stream:
        for index in range(RECORDS):
            stream.write(HEADER.pack(index * PERIOD_MS, FRAME.size))
            stream.write(data)


def read_sds(path):
    with path.open("rb") as stream:
        for index in range(RECORDS):
            header = stream.read(HEADER.size)
            if len(header) != HEADER.size:
                raise ValueError(f"{path.name} ended at record {index}, expected {RECORDS}")
            timeslot, size = HEADER.unpack(header)
            if (timeslot, size) != (index * PERIOD_MS, FRAME.size):
                raise ValueError(f"{path.name} record {index}: timeslot {timeslot}, size {size}")
            payload = stream.read(size)
            if len(payload) != size:
                raise ValueError(f"{path.name} record {index} has a truncated payload")
            yield FRAME.unpack(payload)
        if stream.read(1):
            raise ValueError(f"{path.name} contains data after record {RECORDS - 1}")


def verify_capture(workdir, label, max_error):
    source = read_sds(workdir / f"Audio_In.{label}.sds")
    capture = read_sds(workdir / f"Audio_Out.{label}.p.sds")
    error = max(
        abs(result / OUTPUT_SCALE - (1 - (sample - DC) / PCM_SCALE))
        for inputs, outputs in zip(source, capture, strict=True)
        for sample, result in zip(inputs, outputs, strict=True)
    )
    if error > max_error:
        raise ValueError(f"{label} maximum error {error:.6f} exceeds {max_error:.6f}")
    print(f"{label}: {RECORDS} records verified, maximum error {error:.6f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("prepare", "verify"))
    parser.add_argument("--workdir", type=Path, default=DEFAULT_WORKDIR)
    parser.add_argument("--max-error", type=float, default=0.02)
    args = parser.parse_args()
    if args.command == "prepare":
        args.workdir.mkdir(parents=True, exist_ok=True)
        for label, frame in zip(LABELS, fixture_frames(), strict=True):
            write_fixture(args.workdir / f"Audio_In.{label}.sds", frame)
    else:
        for label in LABELS:
            verify_capture(args.workdir, label, args.max_error)


if __name__ == "__main__":
    main()
