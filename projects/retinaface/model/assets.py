#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Fetch the checkpoint and the few pinned upstream reference inputs."""

import argparse
from hashlib import file_digest
from pathlib import Path
from shutil import copyfileobj
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[3]
DEFAULT_ASSETS = ROOT / ".flow/retinaface/assets"
SOURCE_COMMIT = "1984ad33047f1457df7e8db1ed9013cc5690449d"
SOURCE_URL = f"https://raw.githubusercontent.com/serengil/retinaface/{SOURCE_COMMIT}"
WEIGHTS_URL = "https://github.com/serengil/deepface_models/releases/download/v1.0"
FILES = {
    "retinaface.h5": (f"{WEIGHTS_URL}/retinaface.h5",
                     "ecb2393a89da3dd3d6796ad86660e298f62a0c8ae7578d92eb6af14e0bb93adf"),
    "retinaface.pth": (f"{WEIGHTS_URL}/retinaface.pth",
                      "89a3b1eb5366829ea72e8cd4a935b7131920c65787cef68f19466c2a853ddbf7"),
    "retinaface_model.py": (f"{SOURCE_URL}/retinaface/model/retinaface_model.py",
                           "a9706b39fe3a24745b602f317e9cf77f1429368f3ef8150f94306b9e0f4c2976"),
    "couple.jpg": (f"{SOURCE_URL}/tests/dataset/couple.jpg",
                   "18654b7e11a237846ee6b7d641206503fa90e8b3ad6a949ecb02835ea9a561eb"),
    "img11.jpg": (f"{SOURCE_URL}/tests/dataset/img11.jpg",
                  "c7973a7bc764f40b27ba929448f21a24caa4706a508c97a9317dee06580056f4"),
    "img3.jpg": (f"{SOURCE_URL}/tests/dataset/img3.jpg",
                 "20756f0cec3b946df4f694da093514a2b4ddfbf81b1534b9e52788b916628780"),
}


def verify(path, name):
    with path.open("rb") as contents:
        digest = file_digest(contents, "sha256").hexdigest()
    if digest != FILES[name][1]:
        raise ValueError(f"{path} has SHA-256 {digest}, expected {FILES[name][1]}")
    return digest


def fetch(directory, name):
    path = directory / name
    if not path.exists():
        staging = path.with_suffix(path.suffix + ".part")
        try:
            with urlopen(FILES[name][0], timeout=90) as source, staging.open("wb") as destination:
                copyfileobj(source, destination)
            verify(staging, name)
            staging.replace(path)
        finally:
            staging.unlink(missing_ok=True)
    verify(path, name)
    print(f"Verified {path}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, default=DEFAULT_ASSETS)
    parser.add_argument("--pytorch-weights", action="store_true")
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    for name in FILES:
        if name != "retinaface.pth" or args.pytorch_weights:
            fetch(args.directory, name)


if __name__ == "__main__":
    main()
