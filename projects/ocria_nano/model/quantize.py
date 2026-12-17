# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Check direct ONNX parity, calibrate OCRia and generate its local OSPI model variants."""

import argparse
from collections import Counter
from importlib.metadata import version
import json
import struct
import sys
import tempfile

import numpy as np
import onnx
import onnxruntime as ort
from PIL import Image, ImageDraw, ImageFont
import torch
import yaml

from model import ASSETS, LOGITS, MODELS, OUT, PROJECT, load_model

REPO = PROJECT.parents[1]
sys.path.insert(0, str(REPO / "scripts"))
from create_ai_layer import executorch_pack, export_model, layer_bindings
from quantized_model import (cache_provenance, load_quantized_program, save_quantized_program,
                             sha256, vela_provenance)

VARIANTS = ("fully_accurate", "fully_quantized", "lower_accuracy")
CALIBRATION = ("Invoice 275", "Total 123.45", "SHIP TO", "Open at 09:30", "Friday", "Order 5541",
               "North Avenue", "SKU AX-25", "Your balance", "June 2026", "Acme Supply", "Café au lait")
HOLDOUT = ("Hello OCR", "Line 123", "Receipt 42", "SALE 25%", "Café 42", "East Station")


def image_tensor(image):
    return torch.from_numpy(np.array(image, dtype=np.float32) / 255)


def examples(texts, method):
    """Render reproducible upright text separate from the parity holdout."""
    for i, text in enumerate(texts):
        font = ImageFont.truetype("arial.ttf", (29, 37, 33, 24)[i % 4])
        paper, ink = [(255, 0), (245, 25), (226, 54)][i % 3]
        image = Image.new("L", (320, 320), paper)
        draw = ImageDraw.Draw(image)
        origin = (12 + i % 3 * 9, 20 + i % 5 * 35)
        draw.text(origin, text, font=font, fill=ink)
        if method == "detect":
            yield text, image_tensor(image.convert("RGB")).permute(2, 0, 1).unsqueeze(0)
            continue
        l, t, r, b = draw.textbbox(origin, text, font=font)
        crop = image.crop((l - 4, t - 4, r + 4, b + 4))
        width = min(MODELS[method][1][-1], round(crop.width * 48 / crop.height))
        line = Image.new("L", (MODELS[method][1][-1], 48), paper)
        line.paste(crop.resize((width, 48), Image.Resampling.BILINEAR))
        # ONNX quantizer metadata spans [-128*2/255, 127*2/255].
        yield text, image_tensor(line)[None, None].mul(2).sub(1)


def reference_session(method):
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_DISABLE_ALL
    file = ASSETS / MODELS[method][0]
    if method == "detect":
        source = file.read_bytes()
    else:
        # Preserve the source's ids and confidence while also observing the pre-CTC scores.
        graph = onnx.load(file)
        graph.graph.output.append(onnx.helper.make_tensor_value_info(
            LOGITS, onnx.TensorProto.FLOAT, ["N", 819, "T"]))
        source = graph.SerializeToString()
    return ort.InferenceSession(source, options, providers=["CPUExecutionProvider"])


def decode(scores, charset):
    ids = scores.argmax(axis=1).flatten()
    return "".join(charset[token - 1] for i, token in enumerate(ids)
                   if token and (i == 0 or token != ids[i-1]))


def metrics(method, reference, actual, charset):
    diff = np.abs(reference - actual)
    result = {"mae": float(diff.mean()), "max_abs": float(diff.max())}
    if method == "detect":
        a, b = reference >= 0.55, actual >= 0.55
        result.update(reference_pixels=int(a.sum()), actual_pixels=int(b.sum()),
                      mask_iou=float((a & b).sum() / max(1, (a | b).sum())))
    else:
        result.update(reference_text=decode(reference, charset), actual_text=decode(actual, charset),
                      step_agreement=float((reference.argmax(1) == actual.argmax(1)).mean()))
    return result


def compiler_spec(evidence):
    """Lower locally with the direct OSPI template settings."""
    from executorch.backends.arm.ethosu import EthosUCompileSpec

    spec = EthosUCompileSpec(target="ethos-u85-256", system_config="Ethos_U85_SRAM_OSPI",
                              memory_mode="Shared_Sram", config_ini=str(REPO / ".cmsis/ensemble_vela.ini"))
    evidence.mkdir(parents=True, exist_ok=True)
    spec.dump_intermediate_artifacts_to(str(evidence))
    return spec


def post_train(model, calibration, spec, variant, method):
    from executorch.backends.arm.quantizer import EthosUQuantizer
    from executorch.backends.arm.quantizer.arm_quantizer import (
        get_symmetric_a16w8_quantization_config,
        get_symmetric_a8w4_quantization_config,
        get_symmetric_quantization_config,
    )
    from torchao.quantization.pt2e.quantize_pt2e import convert_pt2e, prepare_pt2e

    configs = {
        "fully_accurate": get_symmetric_a16w8_quantization_config,
        "fully_quantized": lambda: get_symmetric_quantization_config(is_per_channel=True),
        "lower_accuracy": lambda: get_symmetric_a8w4_quantization_config(is_qat=False),
    }
    module = torch.export.export(model, (calibration[0],)).module(check_guards=False)
    # At 320x320 Vela's A16W8 detector requires more than a 4 MiB SRAM bank.
    # Keep the detector at A8W8 and use the higher precision for the smaller recognizer.
    recipe = "fully_quantized" if variant == "fully_accurate" and method == "detect" else variant
    quant = prepare_pt2e(module, EthosUQuantizer(spec).set_global(configs[recipe]()))
    for tensor in calibration:
        quant(tensor)
    return convert_pt2e(quant, fold_quantize=True)


def inspect_pte(pte):
    from executorch.exir._serialize._program import deserialize_pte_binary

    program = deserialize_pte_binary(pte).program
    result = {}
    for plan in program.execution_plan:
        def contract(index):
            value = plan.values[index].val
            return {"shape": value.sizes, "dtype": value.scalar_type.name,
                    "dimension_order": value.dim_order}

        instructions = [instr.instr_args for chain in plan.chains for instr in chain.instructions]
        delegates = [instr for instr in instructions if hasattr(instr, "delegate_index")]
        result[plan.name] = {
            "inputs": [contract(i) for i in plan.inputs],
            "outputs": [contract(i) for i in plan.outputs],
            "activation_arenas_bytes": plan.non_const_buffer_sizes[1:],
            "cpu_operators": dict(Counter(plan.operators[instr.op_index].name for instr in instructions
                                         if hasattr(instr, "op_index"))),
            "delegate_calls": len(delegates),
            "planned_delegate_scratch_bytes": [sum(item.size for item in instr.scratch or ())
                                                for instr in delegates],
            "vela_scratch_bytes": [
                vela_scratch(program.backend_delegate_data[delegate.processed.index].data)
                for delegate in plan.delegates
            ],
        }
    return result


def vela_scratch(data):
    """Read the scratch_size block of an inline Vela command stream."""
    offset = 0
    while offset + 32 <= len(data):
        name, size, external = struct.unpack_from("<16sIB", data, offset)
        payload = offset + 32
        if name.rstrip(b"\0") == b"scratch_size":
            assert size == 4 and external == 0
            return struct.unpack_from("<I", data, payload)[0]
        offset = payload + ((size + 15) & ~15)
    raise ValueError("Vela stream lacks a scratch_size block")


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def validate_bindings(network, pte, active):
    solution_file = PROJECT / "ocria_nano.csolution.yml"
    solution = yaml.safe_load(solution_file.read_text(encoding="utf-8"))["solution"]
    runtime_version, pack = executorch_pack(solution, PROJECT)
    bindings, _, operators = layer_bindings(pte, PROJECT, network, runtime_version, pack)
    if active:
        for name, data in bindings.items():
            (PROJECT / "ai_layer" / name).write_text(data, encoding="utf-8", newline="\n")
        provenance = f'# Compiled with Arm Ethos-U Vela {version("ethos-u-vela")}.\n'
        (PROJECT / "model/network.yml").write_text(
            provenance + yaml.safe_dump({"network": network}, sort_keys=False),
            encoding="utf-8", newline="\n")
    return operators


@torch.no_grad()
def convert(variant, active, lower_only):
    evidence = OUT / variant
    spec = compiler_spec(evidence / "vela")
    tempfile.tempdir = str(evidence)
    charset = json.loads((ASSETS / "rec_latin.charset.json").read_text(encoding="utf-8"))
    assert len(charset) == 818
    network = yaml.safe_load((PROJECT / "model/network.yml").read_text(encoding="utf-8"))["network"]
    network.update(variant=variant, pte=f"ai_layer/{variant}/model.pte", methods={})
    network["quantization"] = {
        "type": "post_training_quantization",
        "quantization": "synthetic",
        "error": {"reference": "Pinned OCRia-nano ONNX Runtime outputs",
                  "recipe": {"fully_accurate": "A8W8 detector, A16W8 recognizer",
                             "fully_quantized": "A8W8 per channel",
                             "lower_accuracy": "A8W4"}[variant],
                  "evidence": f"out/{variant}/parity.json"},
    }
    network["vela"] = vela_provenance(spec, PROJECT)
    programs, report = {}, {}
    for method in MODELS:
        settings = {"graph": f"model/cache/{variant}/{method}.pt2",
                    "safetensors": f"model/cache/{variant}/{method}.safetensors"}
        network["methods"][method] = settings
        if lower_only:
            programs[method] = load_quantized_program(spec.target, PROJECT, {**network, **settings})
            continue
        calibration = [x for _, x in examples(CALIBRATION, method)]
        holdout = list(examples(HOLDOUT, method))
        session = reference_session(method)
        eager = load_model(method)
        float_graph = torch.export.export(eager, (holdout[0][1],))
        torch.export.save(float_graph, evidence / f"{method}_source.pt2")
        # Recalibration uses saved dequantized source weights and restores clipped ReLUs.
        candidate = post_train(load_model(method, native_quantization=False), calibration, spec, variant, method)
        programs[method] = torch.export.export(candidate, (holdout[0][1],))
        save_quantized_program(programs[method], spec.target, PROJECT, {**network, **settings})
        report[method] = []
        for text, tensor in holdout:
            outputs = session.run(None, {"x": tensor.numpy()})
            golden = outputs[-1]
            if method == "recognize":
                assert np.array_equal(outputs[0], golden.argmax(axis=1))
            direct = metrics(method, golden, eager(tensor).numpy(), charset)
            error = metrics(method, golden, candidate(tensor).numpy(), charset)
            report[method].append({"fixture": text, "onnx_to_pytorch": direct, "variant_error": error})
        print(f"{variant} {method}: verified PT2 and saved comparison", flush=True)
        write_json(evidence / "parity.json", report)
    def inspect_edge(edge):
        for method in edge.methods:
            (evidence / f"{method}_edge.txt").write_text(
                str(edge.exported_program(method).graph), encoding="utf-8")

    pte, delegates = export_model(programs, spec, alloc_graph_input=network["alloc_graph_input"],
                                  inspection_callback=inspect_edge)
    record = {"variant": variant, "pte": network["pte"], "pte_bytes": len(pte),
              "delegates": delegates, "method_plans": inspect_pte(pte),
              "vela": {**vela_provenance(spec, PROJECT), "version": version("ethos-u-vela")},
              **cache_provenance(PROJECT, network)}
    artifact = PROJECT / network["pte"]
    artifact.parent.mkdir(parents=True, exist_ok=True)
    artifact.write_bytes(pte)
    record["pte_sha256"] = sha256(artifact)
    write_json(artifact.with_name("generation.json"), record)
    record["operators"] = validate_bindings(network, pte, active)
    write_json(artifact.with_name("generation.json"), record)
    print(json.dumps(record, indent=2), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=VARIANTS)
    parser.add_argument("--active", action="store_true", help="Generate ai_layer root bindings for this variant")
    parser.add_argument("--lower-only", action="store_true", help="Reuse the variant's saved PyTorch graphs")
    args = parser.parse_args()
    torch.set_num_threads(2)
    convert(args.variant, args.active, args.lower_only)
