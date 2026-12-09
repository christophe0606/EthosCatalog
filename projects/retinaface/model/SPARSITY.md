# Ethos-U85 2:4 weight sparsity probe

Vela 5.1.0 selected Ethos-U85 sparse convolution on the 320×320 RetinaFace
graph when the weights had at most two nonzero taps in each group of four
input channels. The command traces for both signed weight formats contained
17 writes selecting `WEIGHT_SPARSITY_SPARSE_2_4`.

The probe zeroed the two lowest-magnitude weights per group, for each output
channel and kernel location. It masked 78 convolution tensors. The RGB stem
kept its existing weights because it has three input channels. The compiler
probe applied the mask directly to the OHWI TOSA constants. The accuracy
probe applied the same mask to the PyTorch caches and used the original 0.9
confidence cutoff and 0.5 IoU criterion for one-to-one FP32 box matches.

| Candidate | Vela estimate at 400 MHz | NPU cycles | SDS faces matched | Couple faces matched |
| --- | ---: | ---: | ---: | ---: |
| A8W4 with 2:4, OSPI | 162.560 ms | 43,871,295 | 1 / 128 | 2 / 2 |
| A8W8 with 2:4, OSPI | 205.367 ms | 56,544,358 | 124 / 128 | 2 / 2 |

OSPI estimates cover the accelerator schedule. The observed W4 schedule
already spends about 110 ms on NPU cycles before including OSPI, CPU
operators or display. An SRAM-only compiler control estimated 98.209 ms
for W4 using 31,056,560 encoded weight bytes and 3,686,400 scratch bytes.
That placement exceeds the E8's SRAM capacity. The full W4 mask also
lost most dense test faces. The recorded board tests use the dense A8W4
deployment.

[Compiler metrics, placement and per-image host results](evidence/sparsity_probe.json)

For reproduction in the benchmark workspace, run `probe_tosa.py` from
`.flow/retinaface/sparse/` on the A8W4 or A8W8 TOSA dump produced by
`quantize.py --lower`. Compile the masked graph with Vela `--output-format raw
--accelerator-config ethos-u85-256 --config .cmsis/ensemble_vela.ini
--system-config Ethos_U85_SRAM_OSPI --memory-mode Shared_Sram
--verbose-register-command-stream --verbose-cycle-estimate`. Run
`host_check.py lower_accuracy` for W4 or `host_check.py fully_quantized` for
W8 with the catalog Python environment.
