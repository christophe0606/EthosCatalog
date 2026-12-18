# SDS audio inversion conversion

The original parameter-free PyTorch function computes `y = 1 - x` independently for each mono sample. One inference consumes 80 samples at 8 kHz, or 10 ms of audio. The DC-removed fixtures span approximately `[-0.9, 0.9]` and their float outputs span approximately `[0.1, 1.9]`. The fixed quantization range covers input `[-1, 1]` and output `[0, 2]`. The exact function is the accuracy reference.

## `forward` tensor ABI

Both tensors are contiguous signed int8 with logical shape `[1, 1, 80, 1]` and dimension order `[0, 1, 2, 3]`. The third axis is time, so the byte layout is 80 consecutive mono samples in chronological order. Each tensor has 80 bytes.

| Tensor | Scale | Zero point | Conversion |
| --- | ---: | ---: | --- |
| Input | `1/127` | `0` | `q_in = clamp(round_even(127*x), -127, 127)` |
| Output | `1/127` | `-128` | `y = (q_out + 128)/127` |

`x` is normalized PCM after DC removal. For a signed PCM code measured in units of `1/32768`, use that scale before quantizing. The scale is specified as the exact ratio `1/127`, serialized by PyTorch as `0.007874015748031496` in the Q/DQ parameters. For input codes `[-127, 0, 127]`, the expected output codes are `[126, -1, -128]`, representing `[2, 1, 0]`. Within `[-1, 1]` the integer reference is `q_out = -1 - q_in`. The complete signed int8 tensor domain also accepts code `-128`, yielding `127`, as verified exhaustively. Keep normal application inputs within the declared `[-127, 127]` quantization range.

At the network-to-event boundary, convert the output to signed int16 with 14 fractional bits. In widened integer arithmetic, use `min(32767, ((q_out + 128)*16384 + 63)/127)` with integer division. This saturates the exact real endpoint `2` to `32767/16384`. The recorder representation has 16,384 codes per unit.

## Conversion and tooling

`model.py` defines the float reference and the affine Q/DQ graph. The quantized graph uses a broadcast INT8 constant with code `-1`, scale `1/127` and zero point `-128`, which represents exactly `1`. The exported subtraction carries the Arm PT2E quantization annotation. ExecuTorch partitions the graph and lowers the quantized subtraction through TOSA. Vela compiles it for `ethos-u85-256` with `Ethos_U85_SRAM_MRAM`, `Shared_Sram` and the repository's [Vela INI](../../../.cmsis/ensemble_vela.ini). The generated AI layer embeds the compiled PTE in MRAM.

The build used Python 3.13.13 on Windows, PyTorch 2.15.0, TorchAO 0.18.0, ExecuTorch 1.6.0 and its matching CMSIS runtime pack, Vela 5.2.0, TOSA Tools 2026.8.0 and safetensors 0.6.2. The source solution declares the model paths and Vela settings. For this host-only conversion, the ignored `.cbuild-mlops.yml` was populated from those declarations without a CMSIS build. Standard CMSIS setup produces the MLOps file for future exports.

After setting up the catalog Python environment and refreshing CMSIS MLOps for this solution, archive the active PTE before regenerating it. Run from the repository root.

```powershell
uv run scripts/create_ai_layer.py --project template_sds_audio --quantize
uv run projects/template_sds_audio/model/verify_pte.py
```

The sole pre-Vela export is `model/model_quantized.pt2` with its tensor cache `model/model_quantized.safetensors`. The only PTE is [ai_layer/fully_quantized/model.pte](../ai_layer/fully_quantized/model.pte). The generated [manifest](../ai_layer/fully_quantized/generation.json) records cache and PTE hashes. The 2,048-byte PTE dispatches one Ethos-U delegate with zero CPU operators. It contains a 656-byte delegate payload. Vela reported one NPU operator, zero CPU operators and 80 bytes of delegate scratch. The ExecuTorch plan reserves 160 bytes for tensors. These are compile-time model sizes.

`verify_pte.py` checks the PTE method, tensor ABI and delegate dispatch. Its diagnostic lowering reproduces the delegate payload byte for byte and emits TOSA for the reference runner. The TOSA graph contains the subtraction, three integer rescalings and their constants. The runner matched the expected output codes for all 256 input codes and all 240 fixture samples. TOSA Tools reported compatibility between the graph's TOSA 1.0.0 format and its 1.1.0d serializer. All reference runs returned valid status.

## Numerical checks

The exported PT2 matched the expected output bit for bit for all 256 possible input codes. Errors below compare dequantized outputs and the expected recorder codes with double-precision `1 - x`. The dense sweep spans `[-1, 1]` inclusive. Residual DC adds `+0.02` to the sine frame and `-0.02` to the triangle frame.

| Inputs | Samples | Maximum absolute error | Mean absolute error | Maximum recorder error |
| --- | ---: | ---: | ---: | ---: |
| Sine | 80 | 0.003678930 | 0.002943144 | 0.003662109 |
| Triangle | 80 | 0.003329059 | 0.002240615 | 0.003356934 |
| Square | 80 | 0.002325584 | 0.002325584 | 0.002319336 |
| Dense sweep | 10,240 | 0.003936623 | 0.001968312 | 0.003964209 |
| Endpoints and zero | 240 | 0 | 0 | 0.000061035 |
| Residual DC | 160 | 0.003142282 | 0.001356505 | 0.003154297 |

[benchmark_frames.safetensors](benchmark_frames.safetensors) contains one frame per waveform. Use keys `<waveform>.input_int8`, `<waveform>.expected_int8`, `<waveform>.reference_float64`, and `<waveform>.expected_recorder_int16`, where `<waveform>` is `sine`, `triangle` or `square`. The test input corresponds to the post-DC PCM values of the demo fixture, with eight periods at 800 Hz. These are host-side model and benchmark references. Board execution and measured latency belong to the subsequent benchmark.
