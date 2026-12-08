# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Load the published speech fixtures using Icefall's streaming feature options."""

from pathlib import Path
import wave

import numpy as np
import torch

from model import FEATURE_BINS, FEATURE_HOP, FEATURE_WINDOW

SAMPLE_RATE = 16_000
CALIBRATION = ("1089-134686-0001", "1221-135766-0002")
HOLDOUT = ("1221-135766-0001",)


def load_audio(path):
    with wave.open(str(path), "rb") as utterance:
        if (utterance.getnchannels(), utterance.getsampwidth(), utterance.getframerate()) != (1, 2, SAMPLE_RATE):
            raise ValueError(f"{path} must contain mono PCM16 at {SAMPLE_RATE} Hz")
        samples = np.frombuffer(utterance.readframes(utterance.getnframes()), dtype="<i2")
    return samples.astype(np.float32) / 32768.0


def feature_windows(samples):
    import kaldi_native_fbank as fbank

    options = fbank.FbankOptions()
    options.frame_opts.samp_freq = SAMPLE_RATE
    options.frame_opts.dither = 0.0
    options.frame_opts.snip_edges = False
    options.mel_opts.num_bins = FEATURE_BINS
    options.mel_opts.high_freq = -400.0
    extractor = fbank.OnlineFbank(options)
    # Icefall supplies 300 ms of zero samples after each file.
    samples = np.pad(samples, (0, SAMPLE_RATE * 3 // 10))
    extractor.accept_waveform(SAMPLE_RATE, samples.tolist())
    for start in range(0, extractor.num_frames_ready - FEATURE_WINDOW + 1, FEATURE_HOP):
        frames = np.stack([extractor.get_frame(index) for index in range(start, start + FEATURE_WINDOW)])
        yield torch.from_numpy(frames).unsqueeze(0)


def load_clips(directory, names, *, gain=1.0):
    directory = Path(directory)
    return {
        name: list(feature_windows(load_audio(directory / f"{name}.wav") * gain))
        for name in names
    }


def load_continuous(directory, names, repetitions):
    """Construct a continuous fixture with short natural pauses between clips."""
    names = tuple(names) * repetitions
    samples = [load_audio(Path(directory) / f"{name}.wav") for name in names]
    pause = np.zeros(SAMPLE_RATE // 2, dtype=np.float32)
    stream = np.concatenate([segment for clip in samples for segment in (clip, pause)])
    transcript = load_transcripts(directory)
    return {"continuous": list(feature_windows(stream))}, {
        "continuous": " ".join(transcript[name] for name in names),
    }


def load_transcripts(directory):
    lines = (Path(directory) / "trans.txt").read_text(encoding="utf-8").splitlines()
    return dict(line.split(maxsplit=1) for line in lines if line.strip())
