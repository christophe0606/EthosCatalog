# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Create and verify the dense RetinaFace RGB565 SDS recording."""

import argparse
from pathlib import Path
from struct import Struct

import numpy as np
from PIL import Image, ImageOps


EDGE = 320
PERIOD_MS = 100
HEADER = Struct("<II")
STREAM_NAME = "RetinaFace_In.0.sds"
STRIP_ROWS = 10
STRIPS = EDGE // STRIP_ROWS
RECORD_BYTES = EDGE * STRIP_ROWS * 2
PORTRAIT = Path(__file__).with_name("astronaut.png")


def patterns():
    with Image.open(PORTRAIT) as source:
        portrait = source.convert("RGB").crop((154, 44, 282, 172))
    frames = []
    for frame_index in range(8):
        frame = Image.new("RGB", (EDGE, EDGE), (35, 41, 47))
        for tile_index in range(16):
            col, row = tile_index % 4, tile_index // 4
            edge = 66 + 2 * ((tile_index + frame_index) % 5)
            tile = portrait.resize((edge, edge), Image.Resampling.LANCZOS)
            if ((row + col + frame_index // 4) % 2) == 1:
                tile = ImageOps.mirror(tile)
            inset = (80 - edge) // 2
            frame.paste(tile, (col * 80 + inset, row * 80 + inset))
        rgb = np.asarray(frame, dtype=np.uint16)
        red, green, blue = rgb.transpose(2, 0, 1)
        packed = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        frames.append(packed.astype("<u2", copy=False).tobytes())
    return frames


def prepare(workdir, frame_count):
    workdir.mkdir(parents=True, exist_ok=True)
    pictures = patterns()
    with (workdir / STREAM_NAME).open("wb") as stream:
        for index in range(frame_count):
            picture = pictures[index % len(pictures)]
            for strip in range(STRIPS):
                stream.write(HEADER.pack(index * PERIOD_MS + strip, RECORD_BYTES))
                start = strip * RECORD_BYTES
                stream.write(picture[start:start + RECORD_BYTES])


def verify(path):
    pictures = patterns()
    with path.open("rb") as stream:
        count = 0
        while header := stream.read(HEADER.size):
            picture = pictures[count % len(pictures)]
            for strip in range(STRIPS):
                timeslot = count * PERIOD_MS + strip
                if len(header) != HEADER.size or HEADER.unpack(header) != (timeslot, RECORD_BYTES):
                    raise ValueError(f"Frame {count}, strip {strip} has an invalid header")
                start = strip * RECORD_BYTES
                if stream.read(RECORD_BYTES) != picture[start:start + RECORD_BYTES]:
                    raise ValueError(f"Frame {count}, strip {strip} has a mismatched or truncated payload")
                if strip + 1 < STRIPS:
                    header = stream.read(HEADER.size)
            count += 1
    if not count:
        raise ValueError("The SDS recording is empty")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("prepare", "verify"))
    parser.add_argument("--workdir", type=Path, required=True)
    parser.add_argument("--frames", type=int, default=120)
    args = parser.parse_args()
    if not 0 < args.frames <= (2**32 - STRIPS) // PERIOD_MS + 1:
        parser.error("Frame count must fit in the SDS timeslot range")
    try:
        if args.action == "prepare":
            prepare(args.workdir, args.frames)
        path = args.workdir / STREAM_NAME
        count = verify(path)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Verified {count} RGB565 frames at {EDGE}×{EDGE}, 16 face tiles per frame")


if __name__ == "__main__":
    main()
