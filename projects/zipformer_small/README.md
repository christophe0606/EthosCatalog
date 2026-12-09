---
category: speech
description: >-
  Streaming English speech recognition using Icefall Zipformer-small and a landscape transcript display on Alif DevKit-E8.
  [Alif startup license](https://alifsemi.com/license/)
catalog: true
---

# Streaming Zipformer-small

This port uses the ~20M-parameter Icefall LibriSpeech streaming transducer. Each encoder invocation advances 320 ms, and the stateless predictor uses two token IDs. The encoder's recurrent caches carry context between chunks. The checkpoint and upstream inference source are Apache-2.0. [Icefall results](https://github.com/k2-fsa/icefall/blob/master/egs/librispeech/ASR/RESULTS.md#smaller-model) · [Checkpoint](https://huggingface.co/desh2608/icefall-asr-librispeech-pruned-transducer-stateless7-streaming-small)

The E8 reads the INT8 model directly from OSPI flash and executes it using the stock ExecuTorch kernels. The shared demo target accepts replayed speech over SDS by default and supports microphone input through the alternate graph. Both graphs use the same streaming recognizer and landscape LCD transcript.

The reused Alif startup code is licensed for use on Alif hardware. [Alif Software License Agreement](https://alifsemi.com/license/)

## Conversion

The PyTorch implementation reproduced the upstream greedy token sequence across 88 overlapping chunks from the three published recordings. The INT8 calibration used two recordings at gains 1.0 and 0.5. On the third recording, the quantized PyTorch model produced the same token sequence as the floating-point reference over 52 chunks. Both had one word error across 48 reference words.

The exported methods are `encoder`, `predictor`, and `joiner`. The benchmark fixture in `model/model_test_data.hpp` records the PT2 archive hashes and expected values for two consecutive encoder windows, independent predictor and joiner calls, and a four-window greedy replay. `model/generate_test_data.py` regenerates it from the selected quantized graphs and a published PCM fixture. [Conversion details](model/CONVERSION.md)

## E8 benchmark

Method wall times are medians of five warmed Release calls built with `-O3 -ffast-math`. Wall time covers one `EmbeddedModule::execute` call, including CPU operators, runtime overhead, and all Ethos invocations. Ethos time sums hardware PMU intervals within that call. Board tensor errors compare to the corresponding quantized PyTorch fixture. The Icefall reference reports the original floating-point transducer's WER on a separate 48-word holdout.

The deployed A8 model uses the optimized predictor. Its three methods and four-window replay were benchmarked again on the DevKit-E8 after the shared runtime refactor. The baseline rows are retained for comparison. [Current A8 measurement](model/benchmark_a8_fast_predictor_ab5aed0.json)

| Variant | PTE | Method or workload | Wall (ms) | Ethos (ms) | Board accuracy | Icefall reference |
| --- | --- | --- | ---: | ---: | --- | --- |
| A8 with optimized predictor | `ai_layer/fully_quantized/fast_predictor/model.pte` | Encoder, recurrent window | 242.509 | 178.270 | Zero tensor RMSE | 2.08% holdout WER |
| A8 with optimized predictor | `ai_layer/fully_quantized/fast_predictor/model.pte` | Predictor | 1.007 | 0.710 | Zero tensor RMSE | 2.08% holdout WER |
| A8 with optimized predictor | `ai_layer/fully_quantized/fast_predictor/model.pte` | Joiner | 5.817 | 5.515 | Zero tensor RMSE and exact top token | 2.08% holdout WER |
| A8 with optimized predictor | `ai_layer/fully_quantized/fast_predictor/model.pte` | Four-window greedy replay | 1,170.008 | 893.119 | Four greedy token IDs match | 2.08% holdout WER |
| Baseline A8 | `ai_layer/model.pte` | Encoder, recurrent window | 242.135 | 178.318 | Zero tensor RMSE | 2.08% holdout WER |
| Baseline A8 | `ai_layer/model.pte` | Predictor | 12.430 | 0.683 | Zero tensor RMSE | 2.08% holdout WER |
| Baseline A8 | `ai_layer/model.pte` | Joiner | 5.815 | 5.516 | Zero tensor RMSE and exact top token | 2.08% holdout WER |
| Baseline A8 | `ai_layer/model.pte` | Four-window greedy replay | 1,225.593 | 893.190 | Four greedy token IDs match | 2.08% holdout WER |
| Fully accurate A16 | `ai_layer/fully_accurate/model.pte` | Encoder, recurrent window | 251.913 | 182.219 | 0.068472 tensor RMSE | 2.08% holdout WER |
| Fully accurate A16 | `ai_layer/fully_accurate/model.pte` | Predictor | 12.470 | 0.741 | 0.00000370 tensor RMSE | 2.08% holdout WER |
| Fully accurate A16 | `ai_layer/fully_accurate/model.pte` | Joiner | 5.834 | 5.544 | 0.000716 tensor RMSE and exact top token | 2.08% holdout WER |
| Fully accurate A16 | `ai_layer/fully_accurate/model.pte` | Four-window greedy replay | 1,229.137 | 907.771 | Token sequence differs from the fixture | 2.08% holdout WER |

Each replay covers 1,280 ms of audio from precomputed log-mel windows. It includes input copies, encoder state feedback, 32 joiner calls, token selection, and predictor updates. A8 matched all four reference IDs over 90 delegate calls. The A16 run emitted token 71 over 120 delegate calls and executed fewer predictor updates than the reference sequence requires. A8 is the deployed model. [Measurements](model/benchmark.yml) ? [A8 evidence](model/benchmark_a8_baseline.json) ? [A16 evidence](model/benchmark_fully_accurate_portable.json)

## Audio and display

The frontend accepts signed mono PCM at 16 kHz and computes 80 log-mel bands with a 25 ms Povey window and a 10 ms frame shift. Its first 39-frame encoder window requires 397.5 ms of capture. Subsequent windows reuse seven frames and advance by 320 ms. The host validation used the CMSIS-DSP RFFT and compared every band against Kaldi-native-fbank across 85 windows of the published recordings. Maximum absolute error was 0.000895.

The microphone graph applies 4× digital gain (+12.0 dB) with PCM16 saturation before feature extraction. The `ZIPFORMER_MIC_GAIN_SHIFT` setting in the demo build selects the number of bits to shift. Use 0 for unity gain, 1 for 2× gain, or 2 for 4× gain. SDS replay retains the input levels in its recordings.

The application uses Helium for PCM conversion, pre-emphasis, windowing, and the decoder's search for the first highest-scoring token. It also keeps up to 128 predictor embeddings in a fixed 256 KiB SRAM1 cache, keyed by the two token IDs. A cache hit reuses the embedding and skips the predictor call. The embedding depends only on those two IDs, so reuse is valid across chunks and SDS patterns. [Frontend](fbank.cpp) · [Token search](kernels/best_token.hpp) · [Predictor cache](nodes_impl/StatelessPredictor.hpp)

The landscape RGB565 renderer wraps complete words and retains the latest 17 lines. Its text buffer accepts incremental token pieces across encoder chunks. At the bottom of the LCD it drops the oldest line and reveals a new bottom line. The token generator verifies the pinned vocabulary before converting SentencePiece boundary markers to spaces.

## Run the demo

Program the selected PTE with `DevKit-E8@ZipformerSmall_ProgramModel` before loading the demo. From the repository root, run either command below to select the audio source. Both write to `projects/zipformer_small/generated/`. Build and load `DevKit-E8@ZipformerSmall_Demo` after each switch. [OSPI programming procedure](../../documentation/alif-e8-flashing.md#program-an-ospi-model)

```powershell
.venv/Scripts/python.exe projects/zipformer_small/app.py
.venv/Scripts/python.exe projects/zipformer_small/app.py --micro
```

The first command selects SDS playback and the second selects the board microphone. For SDS playback, connect the DevKit's MCU USB Device port and run the demo with the SDS graph. The workspace SDS configuration points to the two-pattern playlist. The Python environment needs `pyserial`, `libusb1`, `ifaddr`, and `pyyaml` for the SDSIO Server. Point the replay command at the version 3.1.0 utility from the installed ARM SDS pack. The three commands below fetch the pinned model assets, generate and check the recordings, and play both recordings in sequence.

```powershell
.venv/Scripts/python.exe projects/zipformer_small/model/fetch_assets.py
.venv/Scripts/python.exe projects/zipformer_small/test_data/sds_demo.py prepare
.venv/Scripts/python.exe projects/zipformer_small/test_data/sds_demo.py replay --sds-server "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py"
```

| SDS label | Audio duration | Expected display |
| --- | ---: | --- |
| 0 | 7.59 s | The short passage beginning “after early nightfall” appears in the transcript. |
| 1 | 69.26 s | Four repetitions of the passage beginning “God as a direct consequence” fill the viewport and scroll earlier lines off the top. |

Both use the checkpoint's published PCM fixtures from LibriSpeech by Vassil Panayotov and contributors, licensed CC BY 4.0. The second pattern inserts 480 ms of silence between repetitions, and both patterns end with 960 ms of silence to flush the frontend. The generated `test_data/sds_run/speech_patterns.json` records the reference transcripts, sample durations, and fixture hashes. Run `sds_demo.py verify` to validate those files offline. [LibriSpeech corpus](https://www.openslr.org/12/) · [CC BY 4.0 license](https://creativecommons.org/licenses/by/4.0/) · [SDS playlist](test_data/datatest.sdsio.yml)

After the replay command finishes, the LCD retains the last transcript frame. Restart the demo before running the command again.

## On-board speech replay

All three runs used the same two SDS speech patterns. The current A8 run used the optimized predictor and bypassed the application cache to exercise the full predictor workload. [Current stress result](model/benchmark_sds_usb_deadline_ab5aed0.json)

| Board metric | Current A8 stress run | Earlier A8 baseline | Earlier A8 with application CPU optimizations |
| --- | ---: | ---: | ---: |
| Mean processing time per 320 ms of audio | 300.62 ms | 314.29 ms | 305.57 ms |
| Mean headroom | 19.38 ms | 5.71 ms | 14.43 ms |
| Maximum processing time | 302.21 ms | 355.51 ms | 354.71 ms |
| Windows taking more than 320 ms | **0 of 239** | 62 of 239 | 28 of 239 |
| Maximum latency from features ready to LCD | 353.11 ms | 463.32 ms | 421.00 ms |

### Earlier runs with the baseline A8 model

The baseline and application-only builds used the same A8 PTE with stock ExecuTorch operators. Each replay completed 239 inference windows from 7,685 USB records with identical on-board PCM and token checksums, zero drops, and one waiting window at peak. The two patterns produced 40 and 372 tokens, and the LCD presented 204 frames and scrolled 10 times. The short sequence also matched the A8 host reference. The long sequence had the same token count and a different token checksum from the host reference.

The application kept up with both recordings. The queue absorbed the observed processing overruns. The predictor cache served 154 of 373 requests in the long recording and none of the 41 in the short recording, so headroom depends on the speech. [Baseline board verification](model/benchmark_sds_usb_evidence.json) · [Application CPU verification](model/benchmark_sds_usb_application_cpu.json)

A separate profiling replay measured 245.21 ms in the encoder stage, 46.73 ms across eight joiner calls, and 62.75 ms across five uncached predictor calls in the slowest window. All 28 windows with at least three predictor cache misses exceeded 320 ms. The 211 windows with at most two misses stayed within the period. Stage times include the application wrappers and the PTE calls. [Stage timing counters](model/benchmark_sds_usb_application_cpu.json)

## Deadline stress replay

The current demo build made 1,914 predictor calls, with eight per window and nine in each pattern's first window. The slowest window left 17.79 ms in the 320 ms period. No windows were dropped or queued. The PCM and token checksums matched the previous run, and the LCD scrolled ten times. [Current demo stress measurement](model/benchmark_sds_usb_deadline_ab5aed0.json)

### Earlier measurements

The selected A8 export folds predictor padding and quantization into its embedding table so Ethos-U85 can gather the quantized rows. It continues to use stock ExecuTorch operators. With the application cache bypassed, the board processed 239 windows and made 1,914 real predictor calls. The stress run forced eight calls per window and nine in each pattern's first window. Mean processing took 301.34 ms and the slowest window took 303.62 ms, leaving at least 16.38 ms in the 320 ms period for this workload. There were no overruns, dropped windows, or queued windows. Both token checksums matched the baseline and the LCD scrolled 10 times. [Stress measurement](model/benchmark_sds_usb_deadline_stress.json) · [Reproduction and handoff](model/DEADLINE_HANDOFF.md)

A second DevKit-E8 reproduced the result with byte-identical stress firmware. Mean processing took 301.07 ms and the slowest window took 302.68 ms, leaving 17.32 ms in the period. All 239 windows completed and both PCM and token checksums matched the office run. [Second-board stress measurement](model/benchmark_sds_usb_deadline_home.json)
