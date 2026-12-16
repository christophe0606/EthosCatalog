# Conversion and accuracy

`model.py` loads the upstream ×2 and ×3 EMA checkpoints with PyTorch's weights-only loader and checks every parameter and buffer with a strict state-dict load. On a deterministic 32×32 RGB input, each FP32 `torch.export` graph gives bit-identical output to the corresponding eager model. See [upstream source and license](upstream/README.md).

The host reference uses five held-out textile photographs. The inputs are bicubic downscales of center-cropped byte RGB references, and PSNR is measured after clipping and rounding model outputs to byte RGB. The upstream configuration measures Y-channel PSNR with scale-dependent border cropping. The authors report PSNR and SSIM on Set5, Set14, BSDS100, Urban100 and Manga109. The textile figures apply to a separate image set and RGB preprocessing. [Fixture provenance](fixtures/README.md) · [Published SPAN evaluation](https://www.sciencedirect.com/science/article/pii/S0165168424003244).

| Scale | Input edge | Output edge | Median full-frame RGB PSNR |
| --- | ---: | ---: | ---: |
| ×2 | 160 | 320 | 27.40 dB |
| ×2 | 320 | 640 | 27.65 dB |
| ×3 | 107 | 321 | 26.55 dB |
| ×3 | 213 | 639 | 26.75 dB |

## ExecuTorch conversion issues

The upstream `F.unfold` and `F.fold` use `aten.im2col` and `aten.col2im`, for which the installed ExecuTorch 1.4.1 CMSIS pack has no portable operator components. The deployment experiment replaces these operations with strided unfold and overlap-add operations using supported tensor primitives. The two FP32 versions agree within 3.40e-6 maximum absolute output error on deterministic 30×30 inputs for both scales.

The original full-frame attention graph constructs all 144×144 score matrices for each of six heads and each overlapping window. One FP32 score tensor would take 68.34 MiB for ×3 with 107×107 input or 615.09 MiB for ×2 with 320×320 input. Even one int8 score tensor exceeds the E8's two on-chip SRAM banks combined at each intended frame size. The model has additional live buffers. A tile experiment uses the same pretrained model with bounded input geometry and blends the overlapping reconstructed RGB regions. The tile changes receptive field and pooling context near its boundaries. For the first two ×3 holdouts at output 321×321, a 21-pixel input tile with an 18-pixel shift changes full-frame RGB PSNR by at most 0.068 dB and uses 36 inferences per image.

The installed ExecuTorch emitter accepts one result from `map`, and its generated `et_copy_index` and `sym_size` primitives have no registration components in this CMSIS pack. SPAN needs the attention values and normalization denominators to survive independently through overlap-add. The serial tile experiment statically invokes each window and reassembles both tensors. It is a fixed-shape export strategy whose effectiveness depends on the compiled memory plan.

## First compiled ×3 tile

The `forward` method accepts float32 NCHW `[1, 3, 21, 21]` and returns float32 NCHW `[1, 3, 63, 63]`. The complete 7,325,480-byte PTE contains 105 Ethos-U85 delegates. ExecuTorch plans 2,925,504 bytes for live tensors and the largest Vela delegate scratch allocation is 215,216 bytes. Runtime metadata, stack, frame buffers and I/O require additional memory. Attention and layer normalization stay in floating point while supported convolutions use A16W8 post-training quantization. No weights were retrained.

For the first two 321×321 holdout frames, the pre-Vela graph produced RGB PSNR of 30.3448 dB and 18.9982 dB with tiled reconstruction, compared with 30.4340 dB and 19.0007 dB for the original full-frame model. The matching FP32 tiled results were 30.3661 dB and 18.9974 dB. All 31 CPU operator components used by the PTE resolve against the installed pack.

The board's two-method diagnostic exposed an ExecuTorch/Vela boundary bug in the first SPTB. The 15th delegate call has two int16 outputs in ExecuTorch, `[1,16,21,21]` and `[1,16,10,10]`. Vela emits only the latter. The NPU completes the invocation, then `copy_with_layout_adjustment` returns `InvalidProgram` when the backend copies its 3,200-byte output into the first 14,112-byte tensor. All six ESA blocks show the same dropped output in the complete graph. The shared first ESA projection feeds both the stride-two convolution and a skip branch. Keeping that projection in float separates the branch from its quantized consumers. The legacy quantizer leaves type annotations active when a module-name override is `None`, so the workaround uses `FloatEsaProjection`, which calls the identical convolution with the original parameters in a plain `torch.nn.Module`.

## Mixed-precision stage plan

The repaired diagnostic uses A16W8 post-training quantization for `Conv2d` modules and int16 attention activations. The two BMMs in each window, learned position bias, score stabilization, exponential and denominator reduction run in Ethos-U85 delegates. The safe first SPTB compiles its two four-window score groups into 72 Vela operators each. Its compute plan uses 1,041,120 bytes for live tensors and at most 672,192 bytes for delegate scratch. All 19 SPTB delegate calls and the stem delegate have matching ExecuTorch and Vela tensor counts, element counts and byte widths.

| CPU operations | Reason for float |
| --- | --- |
| Shared first ESA convolution | Keeps the producer outside the fused partition that dropped its outgoing tensor on the board. |
| ELFEB channel shifts | The pinned model implements its fixed one-hot depthwise shifts with functional convolutions. The qualified module-type policy targets the learned convolution modules. The shifts carry no learned activation transform. |
| LayerNorm and GELU | Retain the upstream numerical path around the calibrated convolutions and attention. The global A16 probe had larger worst-case error across multiple operators, so it does not isolate the effect of either operator. |
| Window extraction, overlap-add and final division | Portable tensor layout and overlap operations assemble the window numerators and denominators before normalization. Keeping the merge in FP32 avoids an extra quantization of the overlapping totals. |
| Residual adds, feature gating, pooling and upsampling outside attention | These operators stay in FP32 under the scoped PTQ policy. The captured compiler plan validates memory for that mix. Their quantization would need a separate recipe and output-accuracy check. |

In a pre-Vela check on 15 held-out ×3 tiles, the initial convolution-only and global A16 recipes gave median RGB PSNR of 52.97 dB and 52.89 dB against the original FP32 tile. Minimums were 47.67 dB and 45.53 dB, and max absolute float errors were 0.04228 and 0.06253 on the model's unit-scale output. This comparison supports the mixed-precision scope and leaves individual float-operator sensitivity open.

## Complete ×3 artifact

The compiled deployment runs `stem`, `sptb_0` through `sptb_5`, then `tail`. The first method takes `[1,3,21,21]` float32 NCHW and returns `[1,60,21,21]`. Each SPTB accepts and returns the same shape. The tail consumes the final SPTB output and the saved stem output, then returns `[1,3,63,63]`. Both model-facing tensors and feature tensors use NCHW dimension order.

All eight methods passed the serialized delegate count, element count and byte-width checks. There are 117 delegates and 23 required CPU operator components. The shared ExecuTorch activation arena needs 1,041,120 bytes, and the largest Vela scratch requirement is 672,192 bytes. The 4,589,184-byte segmented PTE uses a 699,440-byte Program shadow, with its 118 data segments starting at offset 699,520. Segment extraction preserved the exact instructions, tensor constants and delegate bytes. The Program can run from SRAM while preserving direct OSPI access to accelerator streams and weights.

The final staged pre-Vela export averaged 52.51 dB against the original FP32 model on 15 held-out LR tiles. The lowest PSNR was 47.89 dB and max absolute error was 0.04021 in unit-scale pixels. At 321×321, the first two complete host frames scored 30.34469 dB and 18.99388 dB against the HR references. Their original full-frame results were 30.43403 dB and 19.00071 dB, so the combined tile and quantization changes were 0.08934 dB and 0.00683 dB on these fixtures. At 639×639, the same two inputs scored 32.34423 dB and 19.13085 dB versus 32.52744 dB and 19.14362 dB full-frame.

Regenerate the configured pre-Vela cache and segmented AI layer from the repository root. The quantizer calibrates the stages in order on 15 tiles drawn from the five calibration images, passing each stage's quantized features to the next stage.

```powershell
uv run scripts/create_ai_layer.py --project span --quantize
```

This writes the 3× binary to `ai_layer/fully_accurate/span_x3.pte` and selects
the fully accurate variant in the root AI layer. Use `model/package_variant.py`
to select another archived pair for deployment.

## ×2 deployment

The ×2 export uses the same eight methods and delegates. Its tail returns float32 NCHW `[1,3,42,42]`. The maximum ExecuTorch arena and scratch are 1,041,120 and 672,192 bytes. The 15 independent ×2 holdout tiles averaged 54.05 dB against original FP32, with minimum 49.76 dB and max absolute error 0.02133. All serialized delegate argument counts, element counts and byte widths match.

The staged pre-Vela model produced 33.57647 and 21.57393 dB RGB PSNR on the first two 320×320 holdout frames, compared with 33.68538 and 21.56040 dB for the full-frame PyTorch model. At 640×640, the same fixtures scored 35.55996 and 21.62938 dB, compared with 35.68943 and 21.62704 dB full-frame.

The DevKit-E8 executed every method at both scales. A complete holdout tile took 17.751 s at ×2 and 17.755 s at ×3, with 745.853 and 749.802 ms measured by the Ethos PMU. The largest sampled absolute difference versus pre-Vela PyTorch was 0.000733. The complete tile measures learned reconstruction from a 21-pixel input and excludes full-frame stitching and I/O. [Board benchmark record](benchmark.yml)

The segmented ×2 PTE is shipped alongside the ×3 PTE at OSPI1 + 5 MiB. To rebuild the ×2 asset and regenerate its flash metadata from the workspace root:

```powershell
uv run projects/span/model/staged_quantize.py --scale 2 --delegate-attention --safe-esa --extract-delegate-segments --output tmp/span-sr2
uv run projects/span/model/add_scale2.py tmp/span-sr2/span_x2_tile21_staged_8_attention_safe_esa.pte --publish
```

## Quantization policies for comparison

Re-lowering the fully accurate ×2 and ×3 caches with ExecuTorch 1.4.1 and Vela 5.1.0 preserved the method interfaces, CPU kernels, constants and activation plans. One delegate in each SPTB reordered its Vela input descriptors and the corresponding ExecuTorch arguments together. Each argument still maps to the same Vela input and offset. The commands, weights, scratch and output descriptors are identical. The release uses the original board-measured PTEs.

The comparison uses the same pretrained weights, 21-pixel LR input tile and eight float32 NCHW method interfaces for both scales. The recipes calibrate on 15 tiles from the five calibration photographs. The host accuracy check uses 15 tiles from five separate holdout photographs.

| Variant | Post-training quantization policy |
| --- | --- |
| `fully_accurate` | A16W8 for learned convolution modules and 16-bit activations in window attention. |
| `lower_accuracy` | A8W8 for learned convolution modules and 16-bit activations in window attention. The reconstruction comparison allows up to 3 dB of RGB PSNR loss against full-frame FP32 on the evaluated fixtures. |
| `fully_quantized` | Global A8W8 annotation with per-channel weights and min/max activation calibration. Unsupported high-rank window operations retain float precision. |

The scoped recipes and the global recipe with `--safe-esa` keep the shared ESA projection in float to avoid the delegate output loss described above. ExecuTorch selects the Ethos-U delegate subgraphs in each named method. The static windows avoid the unsupported `map` primitives and the stage boundaries keep each ExecuTorch activation arena bounded.

Use TorchAO's PT2E `MinMaxObserver` for the global recipe. The probe with the `torch.ao` observer left 1,462 observer-state `copy_` operations in the first SPTB export. PyTorch 2.13.0 then failed to functionalize the graph during ExecuTorch lowering with `expected compiled_fn to be GraphModule`. The TorchAO 0.18.0 observer in the current recipe removes these state updates during PT2E conversion. The first SPTB archives at both scales contain quantized activation boundaries and no observer-state copies.

Vela 5.1.0's TOSA reader rejected the unfiltered global A8 export for the first SPTB. The failed TOSA delegate contains rank-seven INT8 reshape and slice operations in the window layout, plus rank-five INT32 rescale and multiply operations in overlap normalization. The rank filter leaves these window paths in float. On the first SPTB probe, it removed 44 rank-five and 152 rank-six quantize/dequantize operations from the pre-Vela graph. Counts at ranks one, three and four matched the unfiltered export.

The filtered two-method ×3 probe compiled to 556,112 bytes with nine delegates. Its serialized delegate I/O and CMSIS operator checks passed. The first SPTB needs an 882,368-byte ExecuTorch arena and 792,288 bytes of Vela delegate scratch. The global recipe places additional arithmetic in Vela and raises the benchmark scratch requirement.

Build and publish a comparison export from the workspace root. Choose scale `2` or `3` and `lower_accuracy` or `fully_quantized`. The compact JSON report includes original FP32 and pre-Vela fixture outputs for the firmware benchmark, held-out tile accuracy, and the serialized PTE's operator, delegate, and memory plan.

```powershell
$spanScale = 3
$spanVariant = 'lower_accuracy'
$spanOutput = "tmp/span-$spanVariant-x$spanScale"
uv run projects/span/model/staged_quantize.py --scale $spanScale --variant $spanVariant --delegate-attention --safe-esa --extract-delegate-segments --output $spanOutput
uv run projects/span/model/publish_variant.py "$spanOutput/span_x${spanScale}_tile21_staged_8_attention_safe_esa_$spanVariant.pte"
```

Publication keeps the post-Vela PTE in `ai_layer/<variant>/span_x<scale>.pte`.
Its pre-Vela caches and conversion report remain under `model/exports/`.

Both mixed-precision exports have 117 delegates and pass the serialized delegate I/O and CMSIS operator checks. The largest arena is 1,041,120 bytes and the largest delegate scratch region is 672,192 bytes at each scale.

| Scale | Segmented PTE | Program shadow | Median tile PSNR vs FP32 | Minimum tile PSNR vs FP32 | Max absolute float error |
| --- | ---: | ---: | ---: | ---: | ---: |
| ×2 | 4,583,888 B | 701,104 B | 47.00 dB | 40.58 dB | 0.05446 |
| ×3 | 4,589,168 B | 701,128 B | 43.95 dB | 37.35 dB | 0.15020 |

The two frame holdouts are `1916.10` and `1923.995`, listed in that order. Each value measures RGB PSNR against the same HR crop. The mixed-precision frames use the 21-pixel tile and 18-pixel stride before Vela.

| Output geometry | Original full-frame PSNR (dB) | Mixed-precision tiled PSNR (dB) |
| --- | --- | --- |
| 320×320 | 33.68538 / 21.56040 | 33.44630 / 21.54250 |
| 321×321 | 30.43403 / 19.00071 | 30.22565 / 18.94447 |
| 639×639 | 32.52744 / 19.14362 | 32.19404 / 19.08704 |
| 640×640 | 35.68943 / 21.62704 | 35.26571 / 21.60412 |

All eight evaluated frames meet the 3 dB comparison limit. The largest pre-Vela loss is 0.42373 dB at 640×640.

The mixed-precision tail dequantizes a uniform INT8 output immediately before pixel shuffle and denormalization. One code changes final normalized RGB by approximately 0.00390167 at ×2 or 0.00387658 at ×3. Each conversion report records its exact step for sampled fixture comparisons. [×2 conversion evidence](exports/lower_accuracy/x2/conversion.json) · [×3 conversion evidence](exports/lower_accuracy/x3/conversion.json)

### Global INT8 exports with Vela 5.1

Both scales compiled all eight methods with 50 delegates, with one each in `stem` and `tail` and eight in each SPTB. The delegate I/O and CMSIS operator checks passed. The portable components support tensor layout, padding, window extraction and normalization, the shared float ESA projection, and quantization boundaries. The largest activation arena is 882,368 bytes and the largest delegate scratch region is 792,288 bytes at both scales.

| Scale | Segmented PTE | Program shadow | Median tile PSNR vs FP32 | Minimum tile PSNR vs FP32 | Max absolute float error |
| --- | ---: | ---: | ---: | ---: | ---: |
| ×2 | 3,328,944 B | 276,768 B | 40.76 dB | 34.54 dB | 0.09896 |
| ×3 | 3,358,256 B | 276,744 B | 36.21 dB | 31.40 dB | 0.21264 |

The accuracy figures compare 15 held-out tiles at each scale before Vela against the pretrained FP32 tile model.

### Integer tile interfaces with Vela 5.2

Vela 5.2 accepts the quantized shared ESA projection in the diagnostic
SPTB and preserves its delegate outputs. For the fully quantized export,
the rank-four window implementation slices each fixed tile directly and
overlap-adds its padded windows. This removes the CPU unfold operation
and allows the normalization to use a quantized reciprocal and multiply.

The integer interface uses signed INT8 tensors between named methods.
The stem accepts a scale of 1/255 and a zero point of −128, so preparing an
RGB888 benchmark fixture only subtracts 128 from each byte. The method
encodings are recorded in the conversion report. The host decodes the
benchmark's sampled output codes when measuring error in FP32 units.

Each of the eight methods maps to one Ethos-U85 delegate at both scales.
The ExecuTorch programs report zero portable operators. The largest
activation arena is 58,224 bytes at 2× and 64,848 bytes at 3×. Both scales
use up to 823,264 bytes of delegate scratch.

```powershell
.venv/Scripts/python.exe projects/span/model/staged_quantize.py --scale 2 --variant fully_quantized --delegate-attention --rank-four-windows --integer-io --extract-delegate-segments --output tmp/span-int8-x2
```

Use `--scale 3` and a separate output directory for the 3× model. Publishing
an integer-interface export requires zero CPU operators and consistent
delegate I/O in all eight methods.

The refresh rechecked 15 held-out tiles per scale against the original
FP32 tile model. These pre-Vela PSNR values compare RGB after clipping and
rounding to bytes.

| Variant | 2× median / minimum (dB) | 3× median / minimum (dB) |
| --- | ---: | ---: |
| `fully_accurate` | 54.06 / 49.76 | 52.94 / 47.89 |
| `lower_accuracy` | 47.00 / 40.58 | 43.95 / 37.35 |
| `fully_quantized` integer interface | 40.33 / 35.00 | 36.32 / 31.45 |

The [2×](exports/fully_accurate/x2/conversion.json) and
[3×](exports/fully_accurate/x3/conversion.json) fully accurate reports
record the pre-Vela comparisons and compiled model hashes, as do the
lower-accuracy reports for [2×](exports/lower_accuracy/x2/conversion.json)
and [3×](exports/lower_accuracy/x3/conversion.json) and the INT8 reports for
[2×](exports/fully_quantized/x2/conversion.json) and
[3×](exports/fully_quantized/x3/conversion.json).
