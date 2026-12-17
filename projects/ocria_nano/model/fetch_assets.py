# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Retrieve only the pinned, required OCRia model inputs and their documentation."""

import hashlib
import json
from pathlib import Path
from urllib.request import urlopen

REVISION = "10a92129ae8185c0b46404e72b6130b127465824"
BASE_URL = f"https://huggingface.co/llamaindex/OCRia-nano/resolve/{REVISION}"
ASSETS = Path(__file__).resolve().parent / "cache/assets"
FILES = {
    "det.onnx": "d25798f552d3a8f593d569ebfe4abc0b51b4f546e77dc310dbe49148b1efc3a0",
    "rec_latin.onnx": "98c4d195af6f9926c96ee0d7c87f5d0dea77f9b868ffb5cba79a616fc5483cc8",
    "det.meta.json": "ada6b3c5de0800eb43fa81dbec714d47cd2a712a22952ef23cf38c805b27350e",
    "rec_latin.meta.json": "955ab1af09fed77c7da9449693e4a1aab79ca50c9fb258a4c431e9acec0e21dd",
    "rec_latin.charset.json": "28750343723775058ac5f5455bca5d23bd31a9f93d887ae70260e3ac029988d0",
    "config.json": "2a42e6a0bd124229fcdb28e73cd2c16d4077cab677a700b814bd08c0ee3d7c75",
    "README.md": "b3a971c840d677b3b41788bb60761fa4fc1d4b7c7b846f9b8573f75efda4585b",
    "LICENSE": "e371da791402bf9595ecf02adc455905ae453225a978024b9ebe5da9979b16cd",
}


def verify(name):
    path = ASSETS / name
    if hashlib.sha256(path.read_bytes()).hexdigest() != FILES[name]:
        raise ValueError(f"Unrecognized OCRia asset: {name}")
    return path


def write_charset_header():
    """Expose the verified UTF-8 entries to the firmware in read-only storage."""
    entries = json.loads(verify("rec_latin.charset.json").read_text(encoding="utf-8"))
    if len(entries) != 818 or any(not isinstance(entry, str) or not entry or "\0" in entry
                                  for entry in entries):
        raise ValueError("Unexpected OCRia Latin character table")
    lines = [
        "// Generated from the LlamaIndex OCRia-nano Latin character table.",
        "// Licensed under the OCRia-nano Model License in the adjacent LICENSE.",
        "#pragma once",
        "",
        "namespace ocria::model_data {",
        "inline constexpr const char *latin_charset[] = {",
    ]
    for entry in entries:
        literal = "".join(f"\\x{byte:02x}" for byte in entry.encode("utf-8"))
        lines.append(f'    "{literal}",')
    lines.extend(("};", "} // namespace ocria::model_data", ""))
    target = ASSETS / "ocria_latin_charset.hpp"
    target.write_text("\n".join(lines), encoding="ascii")
    print(target)


def main():
    ASSETS.mkdir(parents=True, exist_ok=True)
    for name, digest in FILES.items():
        path = ASSETS / name
        if path.exists():
            verify(name)
        else:
            with urlopen(f"{BASE_URL}/{name}", timeout=60) as response:
                data = response.read()
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f"Downloaded bytes differ from the pinned OCRia asset {name}")
            path.write_bytes(data)
        print(f"{digest}  {name}")
    write_charset_header()


if __name__ == "__main__":
    main()
