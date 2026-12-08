# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate the LCD's token pieces from the pinned Apache-2.0 vocabulary."""

import argparse
import hashlib
import json
from pathlib import Path


VOCABULARY_SHA256 = "49e3c2646595fd907228b3c6787069658f67b17377c60aeb8619c4551b2316fb"
VOCABULARY_SIZE = 500
PROJECT = Path(__file__).resolve().parent


def generate(path):
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != VOCABULARY_SHA256:
        raise ValueError("tokens.txt does not match the pinned Zipformer vocabulary")

    tokens = {int(index): piece for piece, index in
              (line.rsplit(maxsplit=1) for line in raw.decode("utf-8").splitlines())}
    # Blank and the boundary marker have no visible text. Unknown is visible in ASCII.
    display = ["", "", " ? "]
    display.extend(tokens[index].replace("\u2581", " ") for index in range(3, VOCABULARY_SIZE))
    entries = [", ".join(json.dumps(piece) for piece in display[start:start + 8])
               for start in range(0, len(display), 8)]
    return (
        "// Copyright 2026 Arm Limited and/or its affiliates.\n"
        "// SPDX-License-Identifier: Apache-2.0\n"
        "// Generated from the Apache-2.0 Icefall streaming Zipformer vocabulary.\n"
        "// https://huggingface.co/desh2608/icefall-asr-librispeech-pruned-transducer-stateless7-streaming-small\n"
        "#pragma once\n\n"
        "namespace zipformer {\n"
        "inline constexpr const char *tokenPieces[] = {\n"
        + "".join(f"    {entry},\n" for entry in entries)
        + "};\n}  // namespace zipformer\n"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tokens", nargs="?", type=Path,
                        default=PROJECT / "model/downloads/tokens.txt")
    parser.add_argument("--output", type=Path, default=PROJECT / "token_pieces.hpp")
    args = parser.parse_args()
    args.output.write_text(generate(args.tokens), encoding="ascii", newline="\n")


if __name__ == "__main__":
    main()
