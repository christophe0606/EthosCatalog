# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Check the live C++ frontend against the reference online filterbank."""

import argparse
from pathlib import Path
import subprocess
import tempfile
import wave

import kaldi_native_fbank as knf
import numpy as np


def check(executable, scratch, name, samples):
    audio = scratch / "input.pcm"
    output = scratch / "features.f32"
    samples.tofile(audio)
    subprocess.run([str(executable), str(audio), str(output)], check=True)

    options = knf.FbankOptions()
    options.frame_opts.snip_edges = False
    options.frame_opts.dither = 0
    options.mel_opts.num_bins = 80
    options.mel_opts.high_freq = -400
    reference = knf.OnlineFbank(options)
    reference.accept_waveform(16000, (samples.astype(np.float32) / 32768).tolist())
    frames = np.asarray([reference.get_frame(i) for i in range(reference.num_frames_ready)])
    expected = np.asarray([frames[i:i + 39] for i in range(0, len(frames) - 38, 32)])
    actual = np.fromfile(output, dtype="<f4").reshape((-1, 39, 80))
    np.testing.assert_allclose(actual, expected, rtol=0, atol=0.01)
    np.testing.assert_array_equal(actual[:-1, 32:], actual[1:, :7])
    print(f"{name}: {len(actual)} chunks, {np.max(np.abs(actual - expected)):.6g} max absolute difference")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frontend", type=Path, help="Host executable built from zipformer_fbank_host.cpp and fbank.cpp")
    parser.add_argument("waves", metavar="WAV", type=Path, nargs="*")
    args = parser.parse_args()
    executable = args.frontend.resolve(strict=True)
    time = np.arange(32000) / 16000.0
    noise = np.random.default_rng(42).normal(size=len(time))
    tone = np.cos(2 * np.pi * 429 * time) * np.sin(2 * np.pi * 1.7 * time)
    samples = np.r_[np.round(10000 * tone + 120 * noise), np.zeros(16000)].astype("<i2")
    scratch_root = Path(__file__).resolve().parents[1] / "out"
    scratch_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="zipformer-fbank-", dir=scratch_root) as folder:
        scratch = Path(folder)
        check(executable, scratch, "tone plus noise and silence", samples)
        for path in args.waves:
            with wave.open(str(path), "rb") as audio:
                if (audio.getframerate(), audio.getnchannels(), audio.getsampwidth()) != (16000, 1, 2):
                    raise ValueError(f"{path}: expected mono PCM16 at 16 kHz")
                samples = np.frombuffer(audio.readframes(audio.getnframes()), dtype="<i2")
                check(executable, scratch, path.name, samples)


if __name__ == "__main__":
    main()
