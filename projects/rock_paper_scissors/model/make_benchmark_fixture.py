# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare two paired ModelNova SDS frames for a local firmware benchmark."""

import argparse
import hashlib
import math
from pathlib import Path
import struct


FRAME_BYTES = 224 * 224 * 3
OUTPUT_SCALE = 4.433094024658203
INPUT_SHA256 = "64f7dd2feca514be81222560ec98caeb7288e25640afd1eeefd6c47fce28edef"
OUTPUT_SHA256 = "65781b212596ab8337d1c7871105d1fb9fc7e0614a5073eb41dc93b0ff18b6cd"
FRAME_INDICES = (0, 8)


def read_recording(path, digest, payload_bytes):
    contents = path.read_bytes()
    if hashlib.sha256(contents).hexdigest() != digest:
        raise ValueError(f"Unexpected SHA-256 for {path}")
    records = []
    for offset in range(0, len(contents), 8 + payload_bytes):
        timeslot, size = struct.unpack_from("<II", contents, offset)
        payload = contents[offset + 8 : offset + 8 + size]
        if size != payload_bytes or len(payload) != size:
            raise ValueError(f"Invalid SDS record at offset {offset} in {path}")
        records.append((timeslot, payload))
    return records


def write_fixture(inputs, outputs, destination):
    if [timeslot for timeslot, _ in inputs] != [timeslot for timeslot, _ in outputs]:
        raise ValueError("Input and output timeslots differ")
    with destination.open("w", encoding="utf-8", newline="\n") as header:
        header.write(
            "// Locally generated from the pinned ModelNova ML_In/ML_Out.rock.1.sds pair.\n"
            "#pragma once\n#include <cstdint>\n\n"
            "namespace rps_fixture {\n"
            f"struct Frame {{ uint32_t timeslot; int8_t centered[4]; uint8_t rgb[{FRAME_BYTES}]; }};\n"
            "inline constexpr Frame frames[] = {\n"
        )
        for index in FRAME_INDICES:
            timeslot, rgb = inputs[index]
            probabilities = struct.unpack("<4f", outputs[index][1])
            offsets = [math.log(p / max(probabilities)) / OUTPUT_SCALE for p in probabilities]
            centered = [round(offset) for offset in offsets]
            if any(abs(value - rounded) > 1e-6 for value, rounded in zip(offsets, centered)):
                raise ValueError(f"Output at timeslot {timeslot} does not match int8 quantization")
            expected = ", ".join(map(str, centered))
            header.write(f"    {{{timeslot}, {{{expected}}}, {{\n")
            for offset in range(0, len(rgb), 24):
                header.write("        " + ", ".join(map(str, rgb[offset : offset + 24])) + ",\n")
            header.write("    }},\n")
        header.write("};\n}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="Pinned ML_In.rock.1.sds")
    parser.add_argument("output", type=Path, help="Pinned ML_Out.rock.1.sds")
    parser.add_argument("destination", type=Path, help="Local ai_layer/benchmark_fixture.h")
    args = parser.parse_args()
    inputs = read_recording(args.input, INPUT_SHA256, FRAME_BYTES)
    outputs = read_recording(args.output, OUTPUT_SHA256, 16)
    write_fixture(inputs, outputs, args.destination)


if __name__ == "__main__":
    main()
