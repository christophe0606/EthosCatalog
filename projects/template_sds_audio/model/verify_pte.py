# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Verify the packaged INT8 ABI, delegate payload and lowered TOSA numerics."""

import argparse
from pathlib import Path
import tempfile

import numpy as np
import tosa_reference_model
from executorch.exir._serialize._program import deserialize_pte_binary
from executorch.exir.scalar_type import ScalarType
from executorch.exir.schema import DataLocation, DelegateCall
from tosa.Op import Op
from tosa.TosaGraph import TosaGraph

from quantize import ROOT, SHAPE, all_input_frames, fixture_frames, input_codes, output_codes
from create_ai_layer import export_model
from project_config import selected_project
from quantized_model import compile_spec, load_quantized_program, primary_pte_path


def inspect_pte(pte):
    program = deserialize_pte_binary(pte).program
    (plan,) = program.execution_plan
    assert plan.name == "forward" and not plan.operators
    (delegate,) = plan.delegates
    assert delegate.id == "EthosUBackend" and delegate.processed.location == DataLocation.INLINE
    (chain,) = plan.chains
    (instruction,) = chain.instructions
    assert isinstance(instruction.instr_args, DelegateCall)
    assert instruction.instr_args.delegate_index == 0

    (input_index,) = plan.inputs
    (output_index,) = plan.outputs
    for index in (input_index, output_index):
        tensor = plan.values[index].val
        assert tensor.scalar_type == ScalarType.CHAR and tensor.sizes == list(SHAPE)
        assert tensor.dim_order == [0, 1, 2, 3]
    return bytes(program.backend_delegate_data[delegate.processed.index].data), plan.non_const_buffer_sizes


def verify_tosa(tosa):
    graph = TosaGraph.GetRootAs(tosa)
    block = graph.Regions(0).Blocks(0)
    op_names = {value: name for name, value in vars(Op).items() if isinstance(value, int)}
    ops = [op_names[block.Operators(i).Op()] for i in range(block.OperatorsLength())]
    assert ops.count("SUB") == 1
    fixtures = [input_codes(samples) for samples in fixture_frames().values()]
    for codes in [*all_input_frames(), *fixtures]:
        results, status = tosa_reference_model.run(tosa, [codes.numpy()])
        assert status == tosa_reference_model.GraphStatus.TOSA_VALID
        (result,) = results
        np.testing.assert_array_equal(result, output_codes(codes).numpy())
    print(f"TOSA operators: {ops}. All 256 input codes and three 80-sample fixtures match exactly.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, default=ROOT / "out/template_sds_audio/conversion")
    args = parser.parse_args()
    artifacts = args.artifacts.resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    tempfile.tempdir = str(artifacts)

    solution, _, project, _, network = selected_project(None, "template_sds_audio")
    spec = compile_spec(solution).dump_intermediate_artifacts_to(str(artifacts))
    pte = primary_pte_path(project.parent, network).read_bytes()
    payload, buffers = inspect_pte(pte)
    program = load_quantized_program(spec.target, project.parent, network)
    rebuilt, delegates = export_model(program, spec)
    rebuilt_payload, rebuilt_buffers = inspect_pte(rebuilt)
    # The diagnostic compile embeds its artifact path in the PTE metadata.
    # Compare the executable delegate bytes and the checked execution plan.
    assert delegates == 1 and rebuilt_payload == payload and rebuilt_buffers == buffers
    verify_tosa((artifacts / "out.tosa").read_bytes())
    with np.load(artifacts / "output/out_vela.npz", allow_pickle=False) as vela:
        print(f"PTE: {len(pte)} bytes, one delegate call, zero CPU operators, "
              f"delegate payload: {len(payload)} bytes, scratch: {int(vela['scratch_shape'][0])} bytes, "
              f"ExecuTorch memory-plan sizes: {buffers} bytes.")


if __name__ == "__main__":
    main()
