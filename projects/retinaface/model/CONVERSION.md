# RetinaFace conversion

This port uses the pretrained Serengil ResNet-50 RetinaFace model with fixed
320 × 320 input. The TensorFlow HDF5 weights mapped exactly to all 466 tensors
in Serengil's published PyTorch state dict. The PyTorch reference retains all
three class, box and landmark head groups. After reconstructing class
probabilities from logits, all nine outputs agreed with Serengil TensorFlow
with a maximum absolute difference of `4.48e-6` on seven images.
[Reference parity](evidence/tensorflow_parity.json) · [Model terms](NOTICE.md)

The detector export returns six FP32 tensors. The input is application-owned
NHWC RGB in `[0,255]`. Each of strides 32, 16 and 8 returns an NHWC logit
tensor with channels `[background0, background1, face0, face1]`, then an NHWC
box delta tensor with four coordinates per anchor. The firmware uses the two
binary logit differences for the 0.9 probability cutoff, followed by box
decoding and NMS. The landmark branches are only used for host reference
parity because the application displays face rectangles.

The A8W8 deployment leaves input storage with the application and plans
332,400 bytes for its activations and outputs. Its delegate payload matches
the compiler estimate build that allocated input storage in the planned arena.
[Deployment PTE inspection](evidence/fully_quantized_pte.json)

Batch normalization folds into its preceding convolution where possible. Each
remaining pre-activation normalization becomes a depthwise affine 1 × 1
convolution, preserving inference semantics and allowing Ethos delegation.
The fixed input size makes the original alignment crops identity operations.
All three compiled variants delegate the complete backbone, feature pyramid
and detector heads in one invocation. ExecuTorch handles the boundary input
quantization and the six output dequantizations.

## Post-training quantization

Calibration uses the two upstream test images `img11.jpg` and `img3.jpg`
and their mirror images. The separate holdout contains the upstream couple
photo and eight generated 16-face SDS patterns as received by firmware
after RGB565 expansion. The confidence cutoff is 0.9. Post-NMS candidate
boxes match a unique FP32 reference box at IoU ≥ 0.5. The reported minimum
IoU spans every matched box, including the couple photo.

| Variant | Quantization | Boxes matched / FP32 | Minimum IoU | Delegate scratch | Vela estimate per forward |
| --- | --- | ---: | ---: | ---: | ---: |
| `fully_accurate` | A16W8 per channel | 130 / 130 | 0.941 | 13,944,144 bytes | 502.81 ms |
| `fully_quantized` | A8W8 per channel | 130 / 130 | 0.901 | 3,739,056 bytes | 300.68 ms |
| `lower_accuracy` | A8W4 per channel | 129 / 130 | 0.812 | 3,705,216 bytes | 223.42 ms |

The A8W4 difference is one missed tile on SDS frame 7. The minimum matched
IoU on the dense patterns alone is 0.938 for A8W8 and 0.901 for A8W4.
The comparison evaluates agreement with the FP32 port at the application
resolution. The published WIDER FACE mAP for the related TensorFlow
reimplementation is 95.6%, 94.6% and 88.5% on the easy, medium and hard
validation splits at its original evaluation settings.
[A16W8 evidence](evidence/fully_accurate.json)
· [A8W8 evidence](evidence/fully_quantized.json)
· [A8W4 evidence](evidence/lower_accuracy.json)
· [WIDER FACE reference](https://github.com/StanislasBertrand/RetinaFace-tf2#benchmark)

## E8 storage and compute

The compiler estimates use U85-256 at 400 MHz and the catalog's in-place
OSPI memory configuration. They exclude image acquisition, LCD, application
postprocessing and ExecuTorch CPU overhead. A8W8 and A8W4 fit their
delegate scratch separately in a 4 MiB SRAM bank. The full A16W8 performance
schedule exceeds either bank. Its 13.3 MiB scratch is larger than their
combined 8 MiB. Vela's size schedule still uses 13,926,400 bytes of
scratch and estimates 534.32 ms per forward.
[A16W8 size schedule](evidence/fully_accurate_size.json)

The 320 × 320 A8 graphs each execute 12.55 billion dense MACs per frame.
Executing those MACs at the 102.4 GMAC/s nominal peak takes about 122.5 ms.
With Vela's scheduling and OSPI traffic, the faster A8W4 estimate is
223.42 ms per forward, or 4.48 FPS for inference alone.
[A16W8 Vela CSV](evidence/vela_fully_accurate.csv)
· [A8W8 Vela CSV](evidence/vela_fully_quantized.csv)
· [A8W4 Vela CSV](evidence/vela_lower_accuracy.csv)

### Dedicated SRAM trial

We compiled the same dense A8W4 graph with Vela 5.1.0 in `Dedicated_Sram`.
With a 3,840 KiB cache limit, the delegate needed 3,705,216 bytes of fast
scratch in SRAM0 and 307,200 bytes of slow scratch in SRAM1. The weights
stayed in OSPI. Vela's logical slow port represents the weights and slow
scratch together, so the board run is the relevant comparison.

| A8W4 memory mode | Vela estimate | Ethos PMU median | Forward wall median |
| --- | ---: | ---: | ---: |
| Shared SRAM | 223.42 ms | 211.43 ms | 243.40 ms |
| Dedicated SRAM | 224.98 ms | 212.45 ms | 244.44 ms |

Both variants matched 16 of 16 reference boxes with the same minimum
IoU of 0.906, using five calls after one warm-up in the same Release build.
The release keeps Shared SRAM. To reproduce the compiler comparison, lower
the saved A8W4 graph to TOSA and use the same `Ethos_U85_SRAM_OSPI` system
with `--memory-mode=Dedicated_Sram --arena-cache-size=3932160` in Vela.
[Raw board A/B comparison](evidence/dedicated_sram_trial.json)

### INT8 input

The optimized A8W4 export accepts an INT8 RGB tensor. After delegation,
`quantized_inputs: [0]` keeps input quantization parameters in the PTE and
removes the ExecuTorch CPU input quantization operation. The firmware uses
those parameters to build a lookup table at load time and convert RGB565
straight into the model input. The host verification checked all 256
channel values. The NPU delegate is byte-identical to the float-input
A8W4 export, and the six output heads remain FP32.
[INT8 input conversion](evidence/lower_accuracy_int8.json)

## Reproduce

From the catalog root, fetch the pinned files and optionally check independent
TensorFlow parity using the catalog Python environment with TensorFlow and
legacy Keras installed. Pass `--directory` to the fetch script and
`--assets` to the conversion scripts to use another local asset directory.

```powershell
.venv/Scripts/python.exe projects/retinaface/model/assets.py --pytorch-weights
.venv/Scripts/python.exe projects/retinaface/model/validate_reference.py --pytorch-weights .flow/retinaface/assets/retinaface.pth --report .flow/retinaface/reference.json
.venv/Scripts/python.exe scripts/create_ai_layer.py --project retinaface --quantize
```

The first two commands use `.flow/retinaface/assets` by default. The AI
generator quantizes the configured version, saves PyTorch graph and tensor
caches, and writes the project-owned AI layer and PTE. For a host-only
comparison use `--variant` with `quantize.py` to select any of the three
versions. Add `--lower` to also lower through ExecuTorch and Vela. The
host-only command stages each version under `.flow/retinaface/exports`.
