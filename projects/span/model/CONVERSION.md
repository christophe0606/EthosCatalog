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

## ×2 deployment

The ×2 export uses the same eight methods and delegates. Its tail returns float32 NCHW `[1,3,42,42]`. The maximum ExecuTorch arena and scratch are 1,041,120 and 672,192 bytes. The 15 independent ×2 holdout tiles averaged 54.05 dB against original FP32, with minimum 49.76 dB and max absolute error 0.02133. All serialized delegate argument counts, element counts and byte widths match.

The staged pre-Vela model produced 33.57647 and 21.57393 dB RGB PSNR on the first two 320×320 holdout frames, compared with 33.68538 and 21.56040 dB for the full-frame PyTorch model. At 640×640, the same fixtures scored 35.55996 and 21.62938 dB, compared with 35.68943 and 21.62704 dB full-frame.

The DevKit-E8 executed every method at both scales. A complete holdout tile took 17.751 s at ×2 and 17.755 s at ×3, with 745.853 and 749.802 ms measured by the Ethos PMU. The largest sampled absolute difference versus pre-Vela PyTorch was 0.000733. The complete tile measures learned reconstruction from a 21-pixel input and excludes full-frame stitching and I/O. [Board benchmark record](benchmark.yml)

The segmented ×2 PTE is shipped alongside the ×3 PTE at OSPI1 + 5 MiB. To rebuild the ×2 asset and regenerate its flash metadata from the workspace root:

```powershell
uv run projects/span/model/staged_quantize.py --scale 2 --delegate-attention --safe-esa --extract-delegate-segments --output tmp/span-sr2
uv run projects/span/model/add_scale2.py tmp/span-sr2/span_x2_tile21_staged_8_attention_safe_esa.pte --publish
```
