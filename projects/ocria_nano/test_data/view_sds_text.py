# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Display UTF-8 text from an SDS recording."""

import argparse
from pathlib import Path
from struct import Struct
import sys


HEADER = Struct("<II")


def read_text(path: Path):
    """Yield each SDS block's timeslot and decoded text."""
    data = path.read_bytes()
    offset = 0
    while offset < len(data):
        if len(data) - offset < HEADER.size:
            raise ValueError("Truncated SDS record header")
        timeslot, size = HEADER.unpack_from(data, offset)
        start = offset + HEADER.size
        offset = start + size
        if offset > len(data):
            raise ValueError(f"Truncated SDS text at {timeslot} ms")
        yield timeslot, data[start:offset].decode("utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    args = parser.parse_args()

    sys.stdout.reconfigure(encoding="utf-8")
    try:
        for _, message in read_text(args.recording):
            if message:
                print(message, end="" if message.endswith("\n") else "\n")
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
