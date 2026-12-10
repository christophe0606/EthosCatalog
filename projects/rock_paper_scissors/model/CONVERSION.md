# Rock Paper Scissors compiled model

## Source and status

The standalone demo uses the original compiled PTE as a project-specific exception to the pre-Vela catalog workflow. The export is specific to Ethos-U85-256 and the Shared SRAM/MRAM memory system of this port. The project stays out of the model catalog. The upstream report identifies SqueezeNet 1.1 with a four-output convolution at `classifier[1]`. The application sources carry Apache-2.0 notices. The generated model header carries no model-specific license, so the PTE and its C representation are prepared locally and excluded from version control. [Pinned ModelNova demo](https://github.com/Arm-Examples/ModelNova/tree/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB)

The original `rps_alif_model.pth` checkpoint was absent from the public branches, forks and releases reviewed. Fusion Studio documents checkpoint creation in a local training workspace. [ModelNova forks](https://github.com/Arm-Examples/ModelNova/forks) · [ModelNova releases](https://github.com/Arm-Examples/ModelNova/releases) · [Fusion Studio training workflow](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/Documentation/README.md#create-ml-model)

The public alternatives examined were a 640-pixel YOLOv5 object detector and a TensorFire Keras model with a 227 × 227 input. [YOLOv5 model card](https://huggingface.co/uisikdag/yolo-v5-rock-paper-scissors-detection) · [TensorFire browser demo](https://tenso.rs/demos/rock-paper-scissors/)

## Upstream program and quantization

The metadata below was read from the pinned C header in memory using the ExecuTorch FlatBuffer schema. The program is 785,216 bytes, with SHA-256 `fb147f70c54e590bb3c02c30c411963cf2645ee50ce4c3412d6405242e7ac976`. It contains one inference method, `forward`, and ten zero-input methods returning the input and output scale, zero point, quantization bounds, and dtype. The inference plan has one `EthosUBackend` delegate, zero CPU operators, and a 150,544-byte ExecuTorch planned arena. [Program header](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/ML/ai_layer/model/model_pte.h)

| `forward` interface | Shape and type | Scale | Zero point |
| --- | --- | ---: | ---: |
| Input | `[1, 3, 224, 224]` contiguous NCHW signed int8 | 0.018649335950613022 | -14 |
| Output | `[1, 4]` contiguous signed int8 | 4.433094024658203 | -128 |

Both endpoints use `[-128, 127]`. Quantize normalized input as `clamp(round(x / scale) + zero_point, -128, 127)` and dequantize output as `(q - zero_point) * scale`. The output labels, in order, are `PAPER`, `ROCK`, `SCISSORS`, and `UNKNOWN`. The upstream report records post-training quantization with 996 calibration images and 31 delegated NPU operators. Vela `5.1.0` used `ethos-u85-256`, `ETHOS_U85_SRAM_MRAM`, `SHARED_SRAM` and `--optimise=Size`. Its estimates are 924.02 KiB SRAM and 747.64 KiB MRAM. The Vela SRAM estimate and the ExecuTorch planned arena describe different allocations. [Model configuration](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/ML/model_config.h) · [Upstream conversion report](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/ML/ai_layer/model/REPORT.md)

## Image and SDS interfaces

The pinned application passes 224 × 224 interleaved RGB888 frames to CIL and requests NCHW for inference. Its Apache-2.0 predecessor explicitly divides each RGB byte by `255.0f`, subtracts the per-channel ImageNet mean `(0.485, 0.456, 0.406)`, and divides by `(0.229, 0.224, 0.225)`. An independent public fork documents the operation order used by the earlier float CIL release as multiplication by `1/255`, addition of the negated mean, and division by the standard deviation without FMA. That fork reported 116 bit-identical `ML_Out` records against the earlier binary in AppKit-E8 playback. The pinned INT8 CIL archive has no corresponding published INT8 source, so its exact rounding and intermediate values still need a reference comparison. [Pinned runner](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/arm_executor_runner.cc) · [Original source preprocessing](https://github.com/Arm-Examples/ModelNova/blob/ab3eb5762c947a7d50e1006abf9e0741193bac9b/RockPaperScissors/AppKit-E8_USB/algorithm/arm_executor_runner.cc) · [Float CIL parity experiment](https://github.com/MatthiasHertelArm/ModelNova/commit/9575d2059abb5752cf55fa0eca017030e0abcc21)

| SDS stream | Payload bytes | Pinned wire format |
| --- | ---: | --- |
| `ML_In` | 150,528 | 224 × 224 RGB888, interleaved HWC |
| `ML_Out` | 16 | Four little-endian float32 softmax probabilities computed from dequantized logits, in model class order |
| `ML_Result` | 120 | NUL-terminated label in bytes 0–99, little-endian uint16 class index at offset 100, two alignment bytes, little-endian float32 confidence as a percentage at offset 104, and zero padding at offsets 108–119 |
| `ML_RawOutput` | 16 | Four raw signed int8 tensor bytes at offsets 0–3 and twelve zero bytes at offsets 4–15 |

`ML_Result` takes its class and confidence from CIL. The runner formats the label as `UNKNOWN` for confidence below `0.15` or a predicted `UNKNOWN` class. The class field still carries the CIL index. `ML_Out`, `ML_Result`, and `ML_RawOutput` use the same timeslot. Upstream consumes SDS user flag F (bit 5) when opening the two optional streams. [Runner metadata type](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/arm_executor_runner.h) · [Stream configuration](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/algorithm_config.h) · [SDS writer](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/sds_main.c)

## Accuracy reference and validation

The original top-1 accuracy, acceptance threshold, held-out validation set, and quantization error versus float have not been published in the sources reviewed. The upstream recording set includes four `ML_Out` fixtures with 119 records in total. Each record has a 16-byte payload. For every pair of the top probability and another class probability, `ln(p_top / p_class) / 4.433094024658203` is within `1.4e-8` of an integer, consistent with the exported int8 logits. The fixtures contain 48 `ROCK` and 71 `UNKNOWN` argmax predictions. They provide regression values but lack per-frame ground-truth labels for measuring recognition accuracy. [Pinned SDS recordings](https://github.com/Arm-Examples/ModelNova/tree/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/SDS_Recordings) · [Updated fixture provenance](https://github.com/Arm-Examples/ModelNova/commit/5a8ab81)

Use matched upstream SDS records to check the compiled model's scores. The upstream fixtures support regression comparisons, and measuring recognition accuracy would require labeled evaluation data.

## Conversion and runtime issues

- An older upstream CIL archive caused a heap overflow. The upstream fix replaced `cil.a` without a source diff. The cause inside CIL and impact on recognition accuracy are unknown. [Upstream heap fix](https://github.com/Arm-Examples/ModelNova/commit/f5b8b3c55fadd6d4e16526432df15106a565ebfc)
- The upstream stream buffer for `ML_RawOutput` is sized using four floats, while the INT8 runner writes four actual tensor bytes into that zero-filled buffer. A decoder treating the 16 bytes as four floats would misread the logits. [Upstream stream size](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/algorithm_config.h) · [Upstream runner serialization](https://github.com/Arm-Examples/ModelNova/blob/00f61a18a2b47f3f480c21567cdad1b5e42cf83d/RockPaperScissors/AppKit-E8_USB/algorithm/arm_executor_runner.cc)
- The program bytes are preserved. Model preparation checks the PTE's SHA-256 and packages it into aligned read-only MRAM.
