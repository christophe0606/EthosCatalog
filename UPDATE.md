# Catalog PTE refresh

The scope is the 15 demos in the root catalog and the standalone Rock Paper Scissors demo. The catalog PTEs are regenerated from their existing quantized inputs with ExecuTorch 1.6.0 and Vela 5.2.0. Rock Paper Scissors uses the pinned ModelNova binary, which was extracted again and passed its SHA-256 check.

## Problems and corrections

- Some cached CMSIS MLOps descriptions were missing or lacked the model inputs and Vela settings required for regeneration. The refresh read those settings from the checked-in solutions and checked the selected Vela presets against the installed Alif device pack before lowering the existing model caches.
- CMSIS Load returned exit code 1 for RNNoise and Template MRAM. The CMSIS Developer Assistant flash tool programmed both verified Release images directly from their build manifests. Both demos passed their board self-tests.
- MIDI-DDSP's staging manifest describes the segment offsets, sizes and CRCs of a specific PTE. Regeneration changed the segment layout, so the manifest was rebuilt from the new PTE before building the demo.
- EnCodec failed to compile when its staging manifest still carried the previous PTE CRC. Regenerating the manifest exposed a 1,728-byte SRAM0 overflow. The manifest generator now rounds planned activation and temporary pools to the runtime's 32-byte alignment, freeing 3,872 bytes while retaining the planned activation size and the 32 KiB scratch margin.

## Build and board verification

The OSPI checks reused Template OSPI's verified programming preparation firmware after confirming identical preparation source in the demos. Each demo used its own build and model programming manifest.

- Rock Paper Scissors built as `DevKit-E8@Demo` (job `rb-9`). USB SDS playback produced all 194 expected score records across seven recordings. Timestamps and captured scores matched the saved reference captures within the verifier's tolerance.
- Object Detection built as `DevKit-E8@Release` (job `b-11`). The board reported passing network and preprocessing/decoder self-tests and started its live CMSIS Stream graph.
- Template MRAM built as `DevKit-E8@Release` (job `b-15`). The board reported gain 2.0 and a maximum fixture error of 0.000030.
- RNNoise built as `DevKit-E8@Release` (job `b-13`). All fixtures and the 160-frame sequence matched the host output exactly on the board.
- MicroNet keyword spotting built as `DevKit-E8@Release` (job `b-17`). The board passed all 270 inference fixtures and the MFCC check.
- Silero VAD built as `DevKit-E8@Release` (job `b-18`). On the board, six of 192 held-out frames differed at the decision threshold, within the existing acceptance limit. The startup tests passed.

- Template OSPI built as `DevKit-E8@OSPI_Release` (job `b-19`). The preparation firmware reached its programming wait point. The 2,720-byte PTE was programmed separately, and the gain self-test passed with weights read from OSPI.
- RetinaFace built as `DevKit-E8@Demo` (job `b-22`). USB SDS replay captured, inferred and presented all 120 frames. The board reported zero drops, zero pipeline errors and a maximum of 16 faces per frame.
- YAMNet built as `DevKit-E8@Release` (job `b-26`). The board passed its frontend and classification checks, reached live microphone inference and presented results with no drops or pipeline errors. Its strict score-parity check reproduced the documented baseline maximum PTQ error of 0.064208984.
- Handwriting Synthesis built as `DevKit-E8@Release` (job `b-28`). The OSPI CRC and all five method fixtures passed. A UART sentence completed with 175 points on one line.
- RVTTS LPC built as `DevKit-E8@Release` (job `b-30`). The board synthesized and played all 122 blocks for a UART sentence. The generated and played PCM hashes matched, with zero underruns and deadline misses.
- RVTTS FARGAN built as `DevKit-E8@Release` (job `b-32`). The startup checks passed and the board synthesized and played all 123 blocks for a UART sentence. The generated and played PCM hashes matched, with zero underruns and deadline misses.
- MIDI-DDSP built as `DevKit-E8@Release` (job `b-34`). All 26 score windows completed with all 13 instruments and 6,688 played blocks. No synthesis errors, queue starvation, underruns or audio deadline misses were recorded.
- EnCodec built as `DevKit-E8@Demo` (job `b-39`) after the SRAM correction. USB replay returned all 25 blocks with zero encoder or decoder deadline misses and 10.626 dB reconstruction SNR, compared with the recorded 10.624 dB baseline.

- Zipformer built as `DevKit-E8@Demo` (job `b-41`). Both USB speech fixtures completed all 239 inference windows and matched the saved board PCM and token checksums. The transcript scrolled 10 times with zero dropped windows, deadline misses or pipeline errors.
- DTLN AEC built as `DevKit-E8@ReleaseSRAM` (job `b-46`). Both methods passed startup validation. Far-end, near-end and double-talk replay returned all 4,081 hops with successful close and no LCD errors. All three captures matched the saved board captures byte for byte. Far-end echo suppression was 49.60 dB.

After the checks, CMSIS flash verified that the DTLN AEC ReleaseSRAM firmware was already installed. The board booted again, reported model CRC `0031e62f`, passed the startup checks and was left running, ready for USB SDS playback.
