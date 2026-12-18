---
description: SDS replay of test waveforms with event-driven Ethos-U85 inversion, recording, and LCD playback status.
category: audio
---

# SDS audio demo template

This Alif DevKit-E8 demo streams mono audio from SDS playback through DC removal, event-driven ExecuTorch inference on Ethos-U85, and identity postprocessing. SDS records each output frame. The landscape LCD shows **Playback running** during replay and **Playback stopped** between patterns.

`SendToNode` copies each centered PCM frame into a timestamped event. The network copies its result into a second block from the same two-block payload pool. The postprocessor forwards the output buffer unchanged to the recorder and display branches. Recorder feedback releases the next frame and preserves the final output at end of playback. The preprocessor and postprocessor expose reset and context-switch hooks for the graph's playback lifecycle.

## Replay and validate

Select this project's `DevKit-E8@Release` target set in CMSIS Solution, build, load, and run. Connect the board's USB Device port for SDS. Open [audio.sdsio.yml](test_data/audio.sdsio.yml) in the Arm SDS extension and start playback. To run the same playlist from the repository root with SDSIO Server on `PATH`, use the following commands.

```powershell
sdsio-server --control projects/template_sds_audio/test_data/audio.sdsio.yml --workdir projects/template_sds_audio/test_data/sds_run --playback "*" --exit-after-playback
uv run projects/template_sds_audio/test_data/sds_demo.py verify
```

Each input file contains one second of 800 Hz sine, triangle, or square wave at 8 kHz. Samples are little-endian signed 16-bit mono PCM with a DC offset of 3,277 counts, approximately 0.1 of full scale. The amplitude is limited so the largest sample is 32,767. Each record carries 80 samples and advances playback by 10 ms. Run `uv run projects/template_sds_audio/test_data/sds_demo.py prepare` to regenerate the input files.

Open a recording in **SDS Media Viewer** and zoom to about 5 ms to see individual cycles. The audio metadata gives the viewer the 125 µs spacing between samples within each record. The generic SDS signal viewer in CMSIS SDS 1.0.0 rounds those positions to 1 ms ticks, producing vertical segments even for a sinusoid.

After DC removal, `forward` computes `1 - x` on normalized samples. Its result spans approximately 0.1 to 1.9. The recorder stores signed 16-bit samples with 14 fractional bits so outputs above 1.0 fit. Divide each output code by 16,384 to recover its value. The media viewer uses standard PCM normalization by 32,768, so its output amplitudes are half the model values. The validator checks all 100 output frames per pattern, their timestamps, and the maximum absolute error against `1 - x`.

The board waits for the next pattern while the SDS server remains connected. The command-line server's `--exit-after-playback` option ends the USB session after the playlist. Restart the target before opening another server session after that exit.

## Release validation

The AC6 Release build and USB playback passed on DevKit-E8. Each waveform yielded all 100 records at timeslots 0 to 990 ms, including the final record. All 24,000 signed output samples matched the quantized reference bit for bit. Maximum normalized errors against `1 - x` were 0.003662 for sine, 0.003357 for triangle, and 0.002319 for square.

## Graph and benchmark

Run `uv run projects/template_sds_audio/app.py` from the repository root or `uv run app.py` from this directory to regenerate the scheduler and diagram in [generated](generated). The dataflow source and DC removal process one 80-sample block per firing. SendToNode forwards the block and its original SDS timeslot to the event worker and waits for the recorder acknowledgement before releasing the next frame. The input payload and inference result use two blocks from a single CMSIS-RTOS2 memory pool. Once the recorder accepts the final payload, the runner can park the workers and close the output stream so SDS flushes the capture before the playlist advances.

Select `DevKit-E8@Benchmark` to build the standalone benchmark for the same MRAM `forward` method. It checks the model return values and measures each inference independently of SDS and the LCD.

## Model benchmark

The `DevKit-E8@Benchmark` target in the standalone benchmark solution measures 33 calls across the three representative frames on Alif DevKit-E8. ExecuTorch wall time is measured from `forward` invocation to return and includes the Ethos time measured by the NPU PMU. The error is the largest absolute difference in normalized units against the exact `1 - x` reference. The scope ends at the model output. [Benchmark solution](template_sds_audio_benchmark.csolution.yml), [benchmark.yml](model/benchmark.yml), [CONVERSION.md](model/CONVERSION.md).

| Variant | PTE | Method | Median wall time (µs) | Median Ethos time (µs) | Max absolute error | Reference error |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| `fully_quantized` | `ai_layer/fully_quantized/model.pte` | `forward` | 73.965 | 0.7525 | 0.003679 | 0 |

Every checked int8 output matched the quantized reference. The first startup faulted with MRAM contents that differed from the linked image. A DevKit-E8 power cycle restored flash access and the benchmark completed.
