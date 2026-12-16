# RetinaFace MobileNet conversion

The port strictly loads the [FP32 detector checkpoint](NOTICE.md) and exports
`forward` in PyTorch `.pt2` and safetensors format. A separate run of the
upstream PyTorch MobileNet detector matched the port exactly on all 15 inputs
for boxes, two-class probabilities, and five landmarks. The firmware export
drops the landmark head and preserves both class logits for each anchor.
[Parity evidence](evidence/pytorch_parity.json)

## Input and outputs

- Input shape is `[1,320,320,3]`, NHWC, with BGR channels centered by
  `[104,117,123]`. This follows the original PyTorch model's training and
  inference conventions. The linked ONNX webcam example swaps channels before
  subtracting the BGR means.
- Both A8 variants accept signed INT8 input. Store
  `clamp(round_to_even(centered / scale) + zp, quant_min, quant_max)`.
  Read the quantization constants from the PTE's `forward_input0_*`
  accessors. Both published A8 PTEs use scale 1.0739850997924805, zero point
  −13, and numeric range −128 to 127. A16W8 accepts centered FP32.
- Six FP32 NHWC outputs alternate class logits and box deltas at strides
  8, 16 and 32. For each level, the maps have 4 and 8 channels, respectively.
  Two adjacent class logits form the background/face pair for one anchor.
  For each location, the two prior side lengths in pixels are
  `[16,32]`, `[64,128]`, and `[256,512]` at the three strides.
- The prior center is `(location + 0.5) * stride` per axis. Add center
  deltas multiplied by prior size and 0.1. Multiply prior size by
  `exp(0.2 * size_delta)` to obtain the decoded size. The display operating
  point uses a 0.6 face probability and 0.4 IoU for NMS.

## Quantization and lowering

Post-training quantization uses five calibration views of the public-domain
astronaut portrait. The holdout includes a different crop of that portrait,
a black frame, and eight dense RGB565 SDS frames. The dense fixture is also
derived from the portrait. The comparison is against the same model in FP32
at 320×320. It measures quantization fidelity on the local fixtures.
Upstream WIDER FACE results are recorded separately in the [model notice](NOTICE.md).

| Variant | PTE bytes | Vela scratch bytes | ET arena bytes | Vela estimate | Matched boxes at IoU ≥ 0.5 | Minimum IoU |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [A16W8](evidence/fully_accurate.json) | 475,168 | 1,639,168 | 664,800 | 8.067 ms | 129 / 129 | 0.949 |
| [A8W8](evidence/fully_quantized.json) | 468,016 | 819,952 | 122,800 | 5.078 ms | 129 / 129 | 0.855 |
| [A8W4](evidence/lower_accuracy.json) | 229,744 | 819,744 | 122,800 | 5.066 ms | 129 / 129 | 0.675 |

Each archive has one delegated `forward` with 242,732,800 MACs.
The PTEs retain CPU output dequantization. The FP32-input A16W8 variant also
retains CPU input quantization. Vela 5.2.0 compiled all three with
`Ethos_U85_SRAM_MRAM` and `Shared_Sram` for Ethos-U85-256 at 400 MHz.
Only the packed model and command stream are embedded in MRAM.
The separate scratch and arena figures exclude the external input, LCD and
application pools.

## Reproduce the exports

Download the [detector checkpoint](https://drive.google.com/uc?id=1Z-xJW8jK60vfTlmH4BYKRmL52tLPErJY)
to `.flow/retinaface_mobilenet/assets/mobilenet0.25_Final.pth`, or supply
`--weights` explicitly. Run CMSIS setup for the solution to refresh its MLOps
and Vela configuration. From the repository root, with the SDS replay fixture
prepared, run:

```powershell
$fixture = 'projects/retinaface_mobilenet/test_data/sds_run/RetinaFace_In.0.sds'
foreach ($variant in 'fully_accurate', 'fully_quantized', 'lower_accuracy') {
    .venv/Scripts/python.exe projects/retinaface_mobilenet/model/quantize.py --variant $variant --sds $fixture --lower
}
.venv/Scripts/python.exe projects/retinaface_mobilenet/model/select_variant.py fully_quantized
```

The selector updates the solution's model inputs and refreshes the embedded
AI bindings. Run CMSIS setup again if the selected cache inputs change.
