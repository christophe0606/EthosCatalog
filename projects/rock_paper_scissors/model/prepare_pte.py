# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare the locally fetched ModelNova Ethos-U85 PTE for the E8 build."""

import argparse
from hashlib import sha256
from pathlib import Path
import re
from urllib.request import urlopen

REVISION = "00f61a18a2b47f3f480c21567cdad1b5e42cf83d"
UPSTREAM = (
    f"https://raw.githubusercontent.com/Arm-Examples/ModelNova/{REVISION}/"
    "RockPaperScissors/AppKit-E8_USB/algorithm/ML/ai_layer/model/model_pte.h"
)
PTE_SHA256 = "fb147f70c54e590bb3c02c30c411963cf2645ee50ce4c3412d6405242e7ac976"
AI_LAYER = Path(__file__).resolve().parents[1] / "ai_layer"


def program_from(source: bytes) -> bytes:
    if source[4:8] == b"ET12":
        return source

    array = re.search(rb"\bmodel_pte\s*\[\s*\]\s*=\s*\{([^{}]+)\}", source)
    if array is None:
        raise ValueError("Expected the upstream model_pte array or its extracted ExecuTorch program")
    return bytes.fromhex(b" ".join(re.findall(rb"0x([0-9a-fA-F]{2})\b", array[1])).decode("ascii"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, help="Local upstream model_pte.h or extracted .pte")
    args = parser.parse_args()
    if args.source:
        source = args.source.read_bytes()
    else:
        with urlopen(UPSTREAM, timeout=30) as response:
            source = response.read()
    program = program_from(source)
    if sha256(program).hexdigest() != PTE_SHA256:
        parser.error("The program SHA-256 does not match the pinned ModelNova export")

    # Place the unchanged program in read-only MRAM. Keep the upstream bytes local.
    rows = (", ".join(f"0x{byte:02x}" for byte in program[i:i + 16])
            for i in range(0, len(program), 16))
    source_c = (
        f"// Locally generated from ModelNova {REVISION}.\n"
        '#include "model_pte.h"\n\n'
        '__attribute__((aligned(32), section(".rodata.model_pte")))\n'
        "const unsigned char model_pte[] = {\n    "
        + ",\n    ".join(rows)
        + "\n};\nconst unsigned long model_pte_size = sizeof(model_pte);\n"
    )
    source_tmp = AI_LAYER / "model_pte.c.tmp"
    source_tmp.write_text(source_c, encoding="ascii")
    source_tmp.replace(AI_LAYER / "model_pte.c")
    (AI_LAYER / "model.pte").write_bytes(program)
    print(f"Prepared {len(program):,} bytes for Ethos-U85-256")


if __name__ == "__main__":
    main()
