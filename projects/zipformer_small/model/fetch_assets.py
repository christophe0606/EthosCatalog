# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Fetch only the pinned checkpoint, calibration clips and parity references."""

import argparse
import hashlib
from pathlib import Path
import shutil
from urllib.request import urlopen

MODEL_DIR = Path(__file__).resolve().parent
CHECKPOINT_REVISION = "be162ecc09bade73063a671fad9d18220149d25b"
CHECKPOINT_SHA256 = "3222015e7c994de8bc9fd7f03414d6e34e9f81345380d6ee247f55457ac1ff67"
SOURCE = (
    "https://huggingface.co/desh2608/"
    "icefall-asr-librispeech-pruned-transducer-stateless7-streaming-small"
    f"/resolve/{CHECKPOINT_REVISION}"
)
FILES = {
    "exp/pretrained.pt": CHECKPOINT_SHA256,
    "data/lang_bpe_500/bpe.model": "c53433de083c4a6ad12d034550ef22de68cec62c4f58932a7b6b8b2f1e743fa5",
    "data/lang_bpe_500/tokens.txt": "49e3c2646595fd907228b3c6787069658f67b17377c60aeb8619c4551b2316fb",
    "test_wavs/1089-134686-0001.wav": "6bc58a4efdf20daac252b6b1502632601a71efe0308f6757dc1eda34891a7e4f",
    "test_wavs/1221-135766-0001.wav": "5143a6ba93c4b274e2c4ac22deb75c2c48936c853f0519add1de828b6c79cc5a",
    "test_wavs/1221-135766-0002.wav": "65b222837919ccbb924a4e1077413ea7cc6af3e68b663b012a9539d5c05850f0",
    "test_wavs/trans.txt": "d7ba20149421e15b33b7a8029c05a3f130f1a8a804461fecace7dbddc0d5ecd8",
}
REFERENCES = {
    "exp/encoder_jit_trace.pt": "6d2fa2de24f18233d9a56e15efb0ad8713c6920b9015bc86e69c7f88c1af7b8a",
    "exp/decoder_jit_trace.pt": "94f2e9d4a8b700f77e760acc604c477121973b5f2c1d1bdcd541281ef05ea473",
    "exp/joiner_jit_trace.pt": "f36ef76f1a27e62aeb9d7faff261761335a33385ef5dee5478a27a7d4705e301",
}


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def fetch(output, *, references=False):
    output.mkdir(parents=True, exist_ok=True)
    files = {**FILES, **REFERENCES} if references else FILES
    for source, expected in files.items():
        target = output / Path(source).name
        if target.is_file() and digest(target) == expected:
            continue
        temporary = target.with_suffix(target.suffix + ".part")
        try:
            with urlopen(f"{SOURCE}/{source}", timeout=45) as response, temporary.open("wb") as file:
                shutil.copyfileobj(response, file)
            if digest(temporary) != expected:
                raise ValueError(f"SHA-256 mismatch for {source}")
            temporary.replace(target)
        finally:
            temporary.unlink(missing_ok=True)
        print(target.name, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=MODEL_DIR / "downloads")
    parser.add_argument("--references", action="store_true")
    arguments = parser.parse_args()
    fetch(arguments.output, references=arguments.references)
