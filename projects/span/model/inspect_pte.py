#!/usr/bin/env python3
# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Inspect the SPAN PTE's memory plan, delegate stream sizes and CMSIS kernels."""

import argparse
import json
import math
from pathlib import Path
import struct
import sys

from executorch.exir._serialize._program import _get_extended_header, deserialize_pte_binary
from executorch.exir.schema import DelegateCall, Tensor
import yaml

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts"))
from create_ai_layer import components, executorch_pack


ETHOS_DTYPE_BYTES = {"BOOL": 1, "BYTE": 1, "CHAR": 1, "SHORT": 2, "INT": 4}


def inspect_blob(blob):
    position = 0
    summary = {}
    if not blob.startswith(b"vela_bin_stream\x00"):
        raise ValueError("Ethos-U delegate data is missing the Vela start marker")
    while position + 32 <= len(blob):
        name = blob[position:position + 16].rstrip(b"\x00").decode("ascii")
        length = struct.unpack_from("<I", blob, position + 16)[0]
        if position + 32 + length > len(blob):
            raise ValueError(f"Truncated Vela block {name}")
        if name == "scratch_size":
            summary["scratch_bytes"] = struct.unpack_from("<I", blob, position + 32)[0]
        elif name == "weight_data":
            summary["weights_bytes"] = length
        elif name == "cmd_data":
            summary["command_bytes"] = length
        elif name in ("inputs", "outputs"):
            count = struct.unpack_from("<I", blob, position + 32)[0]
            summary[name] = [struct.unpack_from("<9i", blob, position + 36 + 36 * index)
                             for index in range(count)]
        elif name == "vela_end_stream":
            return summary
        position += 32 + (length + 15) // 16 * 16
    raise ValueError("Ethos-U delegate data is missing the Vela end marker")


def inspect_pte(pte):
    binary = deserialize_pte_binary(pte)
    solution_path = ROOT / "projects/span/span.csolution.yml"
    solution = yaml.safe_load(solution_path.read_text(encoding="utf-8"))["solution"]
    result = {"pte_bytes": len(pte), "methods": {}}
    if extended := _get_extended_header(pte):
        result["program_bytes"] = extended.program_size
    for method in binary.program.execution_plan:
        def describe(value_id):
            value = method.values[value_id].val
            if not isinstance(value, Tensor):
                return {"kind": type(value).__name__}
            return {"shape": value.sizes, "dtype": value.scalar_type.name, "dim_order": value.dim_order}

        streams = {}
        for index, delegate in enumerate(method.delegates):
            if delegate.id == "EthosUBackend":
                data = binary.program.backend_delegate_data[delegate.processed.index].data
                streams[index] = inspect_blob(data)
        mismatches = []
        value_mismatches = []
        for chain in method.chains:
            for instruction_index, instruction in enumerate(chain.instructions):
                call = instruction.instr_args
                if not isinstance(call, DelegateCall) or call.delegate_index not in streams:
                    continue
                stream = streams[call.delegate_index]
                input_io, output_io = stream.get("inputs", []), stream.get("outputs", [])
                io_count = len(input_io) + len(output_io)
                if len(call.args) != io_count:
                    mismatches.append({"instruction": instruction_index, "delegate_index": call.delegate_index,
                                       "executorch_args": [describe(arg) for arg in call.args],
                                       "vela_inputs": input_io, "vela_outputs": output_io})
                    continue
                for index, (arg, io) in enumerate(zip(call.args, input_io + output_io)):
                    value = describe(arg)
                    vela_elements = math.prod(dim or 1 for dim in io[:6])
                    if (math.prod(value.get("shape", ())) != vela_elements
                            or ETHOS_DTYPE_BYTES.get(value.get("dtype")) != io[6]):
                        value_mismatches.append({"instruction": instruction_index,
                                                 "delegate_index": call.delegate_index, "argument": index,
                                                 "executorch": value, "vela": io})
        result["methods"][method.name] = {
            "inputs": [describe(index) for index in method.inputs],
            "outputs": [describe(index) for index in method.outputs],
            "activation_arenas_bytes": method.non_const_buffer_sizes[1:],
            "ethos_u_delegates": len(streams),
            "max_delegate_scratch_bytes": max((entry.get("scratch_bytes", 0) for entry in streams.values()),
                                              default=0),
            "cpu_ops": [f"{op.name}.{op.overload}" for op in method.operators],
            "vela_streams": list(streams.values()),
            "delegate_io_count_mismatches": mismatches,
            "delegate_io_value_mismatches": value_mismatches,
        }
    try:
        _, pack = executorch_pack(solution, solution_path.parent)
        _, result["cmsis_operator_components"] = components(pte, pack)
    except ValueError as error:
        result["cmsis_operator_error"] = str(error)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pte", type=Path)
    args = parser.parse_args()
    report = inspect_pte(args.pte.read_bytes())
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
