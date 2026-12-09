# Resume the Zipformer deadline measurements on another DevKit-E8

## Workspace state

The verified demo before the deadline work is commit `d24a5d3` on `main`. The optimized conversion and its artifacts are subsequent working-tree changes. Preserve those files when moving the workspace or resuming in a fresh session.

The selected model is `ai_layer/fully_quantized/fast_predictor/model.pte`, relative to `projects/zipformer_small`. It is 20,264,880 bytes and has SHA-256 `0d7b5553a737d342021804104ed31758f4b8afdeeb09a493b560778d273c924e` and CRC32 `0xb65b900d`. The baseline at `ai_layer/model.pte` has CRC32 `0x73051cb8`. Use the generated layer and board firmware that match the PTE you program.

The conversion folds the predictor's broadcast validity mask and table quantization into a quantized embedding table with a zero row for negative startup IDs. The predictor passed exact host comparisons for all 250,000 valid token pairs and 3,009 additional pairs with negative IDs. The encoder and joiner PT2 graphs and tensors retain their baseline hashes. The combined PTE contains recompiled encoder delegates and uses stock ExecuTorch 1.4.1 operators. [Conversion details](CONVERSION.md)

## Program and run

1. Build `DevKit-E8@ZipformerSmall_Demo` with CMSIS Developer Assistant to generate the application run description. The project uses AC6 6.24.0, the ExecuTorch 1.4.1 pack, and SDS 3.1.0.
2. From the repository root, generate the model-only flash description.

   ```powershell
   .venv/Scripts/python.exe scripts/create_model_flash.py --project zipformer_small --run out/EthosCatalog+DevKit-E8.cbuild-run.yml --output out/zipformer_small-fast-predictor-model.cbuild-run.yml --algorithm board/flash/DevKit-E8_IS25WX.FLM
   ```

3. Build and load `DevKit-E8@ZipformerSmall_ProgramModel` with CMSIS Developer Assistant. Stop at `model_programming_wait` and verify `model_programming_ready = 1`, `app_stage = 5`, `app_error = 0`, and `app_service_error = 0`. Stop the debug session to free the probe, then use the CMSIS `flash` tool with the model-only description. The 20 MB transfer took about two minutes on the office board. [Repository flash procedure](../../../documentation/alif-e8-flashing.md#program-an-ospi-model)
4. Select `DevKit-E8@ZipformerSmall_Benchmark` for separate method timings or `DevKit-E8@ZipformerSmall_Demo` for speech recognition and LCD. Run `app.py` for SDS or `app.py --micro` for microphone input before building the demo. Both commands replace the graph in `generated/`. Build and load the selected target. Check that model verification reports CRC32 `0xb65b900d` before interpreting timings.

## Replay the test speech

Connect the DevKit's MCU USB Device port for SDS. From the repository root, verify the existing fixtures or regenerate them from the pinned assets if they are absent.

```powershell
.venv/Scripts/python.exe projects/zipformer_small/test_data/sds_demo.py verify
```

Use the SDS 3.1.0 utility to run the two recordings in order. The inputs contain 759 and 6,926 records, for 76.85 seconds of audio.

```powershell
.venv/Scripts/python.exe projects/zipformer_small/test_data/sds_demo.py replay --sds-server "$env:CMSIS_PACK_ROOT/ARM/SDS/3.1.0/utilities/sdsio-server.py"
```

The board has 23 and 216 encoder windows for those recordings. The baseline board token checksums are `0x63a822cf` and `0xeff70c20`, and the PCM checksums are `0xc8f20269` and `0xf51da00d`. The long recording exercises ten LCD scrolls. The per-pattern reports are in `zipformer_sds_reports`; processing time in milliseconds is ticks multiplied by 1,000 and divided by `zipformer_demo_stats.timer_hz`.

The stress firmware bypasses the application cache while retaining the miss path and renews the prediction after every encoder frame, including blank frames. This forces eight real predictor calls per window plus one initialization call in each pattern's first window. Expected counts are 185 and 1,729 real calls, with zero cache hits. The stress firmware reports the counters via UART4 only after replay ends. The normal demo uses its predictor cache and updates the prediction when it emits a token.

The session's temporary stress changes are saved in [deadline_stress.patch](../test_data/deadline_stress.patch). Generate the SDS graph with `app.py` and use `git apply projects/zipformer_small/test_data/deadline_stress.patch` before building the demo. Connect the USB virtual COM port to UART4 and open it through CMSIS Developer Assistant at 115,200 baud. After replay, collect the two `ZIP_RUN` lines and reverse the patch with `git apply -R projects/zipformer_small/test_data/deadline_stress.patch`.

## Measurement and next check

The office board completed the stress replay in CMSIS build `b-94`, run `r-95`. All 239 windows completed, and all 1,914 predictor requests executed the PTE. The maximum was 303.62462 ms and the mean was 301.34027 ms. Both PCM and token checksums matched the baseline. There were zero overruns, drops, or queued windows, and the LCD scrolled ten times. These results establish the deadline for the recordings and load used in the test. [Raw counters and firmware hash](benchmark_sds_usb_deadline_stress.json)

The test patch has been removed from the application sources. The office board was left running the normal SDS demo in build `b-96`, run `r-97`, with firmware SHA-256 `c90b0c667c3fd9d7760449b24482a4b5ef7b9c20fcb1208d291acd2f5c8081bb`. UART confirmed SDS USB initialization after the final load.

On December 9, the home board reached the programming wait in session `d-3` and accepted the full OSPI model. The first connection had stalled in a Secure Enclave service call. Reopening the debug session with the same preparation firmware resolved the startup stall. The independent benchmark `b-4/d-5` verified CRC32 `0xb65b900d`, recorded zero maximum tensor error for each method, and matched the four replay token IDs `[266, 54, 36, 31]`. The median predictor call took 1.007 ms. [Home-board method samples](benchmark_a8_fast_predictor.json)

The home-board stress replay `b-6/r-7` used the same firmware as the office stress replay. All 239 windows completed with 1,914 uncached predictor calls, no overruns or dropped windows, and the same PCM and token checksums. The maximum was 302.676955 ms, leaving 17.323045 ms. [Home-board stress counters](benchmark_sds_usb_deadline_home.json)

The home board is running the normal optimized SDS demo from build `b-8`, run `r-9`. UART confirmed USB initialization after loading. The firmware hash matches the normal office build.
