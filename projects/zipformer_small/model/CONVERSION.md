# Streaming Zipformer-small conversion

The source is Icefall’s 20.3M-parameter LibriSpeech streaming transducer with a Zipformer encoder and stateless predictor. The published checkpoint reports 3.94% WER on test-clean and 9.79% on test-other with greedy search and a 320 ms chunk. The model card declares Apache-2.0. The checkout pins its model revision and SHA-256 digests in `fetch_assets.py`. [Icefall results](https://github.com/k2-fsa/icefall/blob/master/egs/librispeech/ASR/RESULTS.md#smaller-model) · [Model and license](https://huggingface.co/desh2608/icefall-asr-librispeech-pruned-transducer-stateless7-streaming-small)

## Streaming tensor contract

| Method | Inputs | Outputs |
|---|---|---|
| `encoder` | Float32 log-mel features `[1,39,80]` followed by 35 state tensors | Float32 embeddings `[1,8,256]` followed by the updated states |
| `predictor` | Int32 token IDs `[1,2]` | Float32 context embedding `[1,512]` |
| `joiner` | Float32 encoder frame `[1,256]` and predictor embedding `[1,512]` | Float32 token scores `[1,500]` |

Advance 32 features per encoder call and carry the final seven into the next window. Initialize all recurrent tensors to zero at stream start. The encoder groups state by cache kind across five stacks with downsampling factors `1,2,4,8,2`. Count inputs are int64 and the remaining caches are float32. A single set of input caches occupies 1,091,664 bytes. ExecuTorch lowering returns the five updated counts as int32, so widen them to int64 before feeding them back. Greedy decoding initializes the predictor with two blank IDs, takes the largest joiner logit once per encoder output frame, and advances the predictor on each emitted nonblank token.

| State indices | Cache kind | Shape for each stack |
|---|---|---|
| 0–4 | Past frame count | `[2,1]` |
| 5–9 | Cumulative average | `[2,1,256]` |
| 10–14 | Attention keys | `[2,L,1,192]` |
| 15–19 | First value cache | `[2,L,1,96]` |
| 20–24 | Second value cache | `[2,L,1,96]` |
| 25–29 | First convolution context | `[2,1,256,30]` |
| 30–34 | Second convolution context | `[2,1,256,30]` |

The parameter `L` equals 64 divided by each stack’s downsampling factor.

The feature extractor uses mono 16 kHz, normalized PCM, a 25 ms Povey window and 10 ms feature shift, without dithering or edge snipping. It uses 80 Kaldi log-mel bins between 20 and 7600 Hz. Parity on complete published WAVs follows Icefall’s 300 ms of zero waveform padding at end of file. [Icefall reference decoder](https://github.com/k2-fsa/icefall/blob/6e15e85cd0792f89d64907dc31226f3d54ccecea/egs/librispeech/ASR/pruned_transducer_stateless7_streaming/jit_trace_pretrained.py)

## Reproduce the host conversion

Run the following commands from the catalog root after setting up the catalog Python environment. The optional dependencies are used for host feature extraction and SentencePiece decoding.

```powershell
uv pip install -r projects/zipformer_small/model/requirements-conversion.txt
uv run python projects/zipformer_small/model/fetch_assets.py --references
uv run python projects/zipformer_small/model/validate.py
uv run python projects/zipformer_small/model/quantize.py --variant fully_accurate
uv run python projects/zipformer_small/model/quantize.py --variant lower_accuracy
uv run python projects/zipformer_small/model/quantize.py --variant fully_quantized
uv run python projects/zipformer_small/model/quantize.py --fast-predictor-only
uv run python scripts/create_ai_layer.py --project zipformer_small
```

The `--lower` argument additionally lowers a variant to a named-method ExecuTorch PTE and records plan sizes, delegated calls and the CPU operator set. Native graph and Safetensors caches precede Vela partitioning. Calibration uses the 1089-134686-0001 and 1221-135766-0002 release clips at full and half amplitude, with recurrent teacher inputs. Only 1221-135766-0001 measures quantized speech accuracy. The small holdout measures conversion drift, so LibriSpeech test-set WER remains a separate quality measure.

| Variant | PTQ policy |
|---|---|
| `fully_accurate` | Prefer int16 activations and per-channel int8 weights wherever supported |
| `lower_accuracy` | Prefer int8 activations and weights, with int16 activations in linear modules |
| `fully_quantized` | Use int8 activations and per-channel int8 weights wherever the quantizer supports them |

## Floating-point equivalence

The reconstructed eager model emitted identical greedy token sequences to the official TorchScript references over all 88 chunks of the three published demo WAVs. Both models made 2 word errors across their 77 reference words. On the same reference inputs the maximum absolute encoder embedding error was `1.49e-7` and the maximum cache error was `8.20e-5`. Predictor and joiner outputs agreed exactly.

The fixed-shape wrapper evaluates the original Zipformer stacks and returns the recurrent state in Icefall order. It bypasses the upstream variable-length assertion, which uses a tensor `.item()` check on input length. Full 39-frame windows at the board entry point always contain eight valid output frames.

## Quantized holdout

The fully quantized and fully accurate PyTorch models emitted the same tokens as floating point for all 52 holdout chunks. All three made one word error across 48 reference words, a WER of 2.08%. These measurements use the PyTorch caches before Vela partitioning.

The lower-accuracy variant made two word errors on the same holdout, a WER of 4.17%. It substituted one word relative to the floating-point transcript, an increase of 2.08 percentage points from the floating-point WER.

| Method output on matched inputs | Fully accurate RMSE / max abs | Lower accuracy RMSE / max abs | Fully quantized RMSE / max abs |
|---|---:|---:|---:|
| Encoder embeddings | 0.002012 / 0.035914 | 0.005568 / 0.047728 | 0.005533 / 0.046603 |
| Encoder caches | 0.035913 / 22.447254 | 0.160613 / 28.069904 | 0.160325 / 28.069904 |
| Predictor embeddings | 0.000482 / 0.007450 | 0.002605 / 0.223530 | 0.002605 / 0.223530 |
| Joiner logits | 0.043362 / 1.088169 | 0.132119 / 1.661183 | 0.132080 / 1.661184 |

For a direct `torch.export.load()` of the saved graphs, register the decomposed quantization and layout operators first by importing `torchao.quantization.pt2e.quantize_pt2e` and `executorch.exir.passes.dim_order_ops_registry`. The Arm quantizer inserts a layout cast at each int64 encoder count input. A single-window probe with first-stack frame counts from 160 to 10,485,760 yielded finite outputs and an encoder RMSE between 0.00545 and 0.00881.

The continuous host fixture concatenates all three clips four times with half-second pauses. It processes 371 chunks, approximately 119 seconds of audio, with the same encoder and predictor state throughout. On its 308 words, the fully quantized PyTorch export made 19 word errors (6.17% WER) and the floating-point model made 25 (8.12%). Encoder embedding RMSE on floating-point reference inputs was 0.010920. Reproduce the fixture with `validate.py --cache projects/zipformer_small/model/exports/fully_quantized --continuous 4`.

## ExecuTorch lowering issue

The original quantized streaming encoder expresses the pooling denominator as a reciprocal of an integer frame-count tensor. PyTorch promotes the input implicitly and computes a floating-point result. ExecuTorch 1.4.1’s Arm pass translated it to TOSA `RECIPROCAL` with the input still int32, which the TOSA type checker rejected. The project’s `portability.py` makes PyTorch’s existing promotion explicit on the exported graph before Vela. The fix matched the original quantized embeddings and cache outputs bit for bit on two consecutive speech chunks. A reduced streaming pooling graph also compiled after applying the fix, with two Ethos delegates. ExecuTorch performs the full partitioning.

The initial A16 compilation encountered a second pooling issue. ExecuTorch synthesized an int16 depthwise convolution weight for cumulative sums, and that TOSA profile requires an int8 weight for int16 activations. The A16 quantization policy now leaves cumulative sums in FP32. The corrected full A16 PTE uses portable `cumsum`, 24 Ethos delegates, and 21,239,936 bytes of model storage. The lower-accuracy PTE uses 15 delegates and 21,078,144 bytes.

## Ethos-U85 artifact

The catalog generator lowered the fully quantized baseline into the 21,032,832-byte `ai_layer/model.pte` and mapped every CPU fallback operator to ExecuTorch pack 1.4.1. Its SHA-256 is `22efb6e2fdeb44c9d496c93e7cb62cf351fee0345b1ce898665da60124e43ada`.

| Method | Ethos delegates | CPU kernel calls | Planned arena bytes |
|---|---:|---:|---:|
| Encoder | 12 | 167 | 1,123,968 |
| Predictor | 2 | 5 | 8,208 |
| Joiner | 1 | 3 | 3,328 |

The counts above come from the serialized ExecuTorch execution plans. They describe the compiled graph and its planned arenas. Board runtime and streaming deadlines require separate measurements.

The A16 encoder's recurrent window has 0.068472 embedding RMSE against the pre-Vela fixture. On-device greedy replay with stock ExecuTorch kernels returns token `71` in place of `[266, 54, 36, 31]` on the CRC-verified A16 PTE. The verified A8 board replay matched the fixture. [A16 board results](benchmark_fully_accurate_portable.json) ? [A8 board results](benchmark_a8_baseline.json)

## Predictor embedding lookup

The baseline predictor gathers two float embeddings and multiplies them by a broadcast mask to handle negative startup IDs. The optimized export adds a dedicated zero row, clamps negative IDs to its index, and quantizes the table once using the existing A8 activation parameters. Token ID zero still selects its learned embedding. Vela delegates the quantized gather and convolution to Ethos-U85. The predictor's CPU operators are the stock scalar add for the two row indices and the output dequantizer.

`quantize.py --fast-predictor-only` regenerates the optimized predictor cache from the saved fully quantized predictor without recalibrating the model. It preserves the original encoder and joiner caches. Host checks matched the original predictor outputs exactly for all 250,000 valid token pairs and 3,009 additional pairs containing negative startup IDs.

## Time-major pointwise projections

`quantize.py --time-major-pointwise` retains the original width-one convolution weights and changes their representation to a linear projection over each time frame before calibration. It writes a separate cache under `model/exports/time_major_<variant>/`. In an isolated Vela test, a 256-to-512 projection with a GLU used one Ethos delegate and 0.13 MB of estimated off-chip weight traffic. Its CPU boundary required only the pack's quantize and dequantize operators.

A rewrite applied to the already-quantized graph preserved most of the host transcript, with 2 errors across 77 words for both graphs, and lowered all 40 rewritten projections to CPU calls. That export requires a CPU `aten::linear` kernel outside the installed runtime pack. The pre-calibration approach produced four errors across the 48-word holdout, compared with the baseline's one. Board timing and speech quality determine release selection.

`package_variant.py` selects a lowered PTE and its companion `lowering.json`. It uses the project's saved calibration archives to produce the app's AI layer and the matching firmware fixture. PTEs for different variants keep distinct paths under `ai_layer/`. Program the selected PTE through the repository's OSPI handoff before running its matching firmware. [OSPI programming procedure](../../../documentation/alif-e8-flashing.md#program-an-ospi-model)
