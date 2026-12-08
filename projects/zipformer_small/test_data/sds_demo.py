# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare, verify or replay two speech patterns for the Zipformer SDS demo."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from time import perf_counter
import wave

DIRECTORY = Path(__file__).resolve().parent
DOWNLOADS = DIRECTORY.parent / "model" / "downloads"
WORKDIR = DIRECTORY / "sds_run"
CONTROL = DIRECTORY / "datatest.sdsio.yml"
STREAM = "Zipformer_In"
SAMPLE_RATE = 16000
SAMPLE_BYTES = 2
RECORD_MS = 10
RECORD_BYTES = SAMPLE_RATE * SAMPLE_BYTES * RECORD_MS // 1000
PAUSE_RECORDS = 48
TAIL_RECORDS = 96
HEADER = struct.Struct("<II")
MANIFEST = "speech_patterns.json"
REPLAY_TIMEOUT = 180
PATTERNS = (
    ("short speech", "1089-134686-0001", 1),
    ("continuous speech for LCD scrolling", "1221-135766-0001", 4),
)
SOURCE_SHA256 = {
    "1089-134686-0001": "6bc58a4efdf20daac252b6b1502632601a71efe0308f6757dc1eda34891a7e4f",
    "1221-135766-0001": "5143a6ba93c4b274e2c4ac22deb75c2c48936c853f0519add1de828b6c79cc5a",
    "trans": "d7ba20149421e15b33b7a8029c05a3f130f1a8a804461fecace7dbddc0d5ecd8",
}


def verify_source(path, asset):
    if hashlib.sha256(path.read_bytes()).hexdigest() != SOURCE_SHA256[asset]:
        raise ValueError(f"SHA-256 mismatch for {path.name}. Run model/fetch_assets.py.")


def read_speech(downloads, utterance):
    wav_path = downloads / f"{utterance}.wav"
    verify_source(wav_path, utterance)
    with wave.open(str(wav_path), "rb") as source:
        if (source.getframerate(), source.getnchannels(), source.getsampwidth(),
                source.getcomptype()) != (SAMPLE_RATE, 1, SAMPLE_BYTES, "NONE"):
            raise ValueError(f"{wav_path.name} must contain 16 kHz mono PCM16")
        return source.readframes(source.getnframes())


def prepare(workdir, downloads):
    transcription = downloads / "trans.txt"
    verify_source(transcription, "trans")
    references = dict(
        line.split(maxsplit=1)
        for line in transcription.read_text(encoding="utf-8").splitlines()
        if line.strip()
    )
    workdir.mkdir(parents=True, exist_ok=True)
    manifest = []
    for label, (name, utterance, repetitions) in enumerate(PATTERNS):
        speech = read_speech(downloads, utterance)
        pcm = bytes(PAUSE_RECORDS * RECORD_BYTES).join([speech] * repetitions)
        pcm += bytes(TAIL_RECORDS * RECORD_BYTES)
        pcm += bytes(-len(pcm) % RECORD_BYTES)
        path = workdir / f"{STREAM}.{label}.sds"
        with path.open("wb") as destination:
            for record, offset in enumerate(range(0, len(pcm), RECORD_BYTES)):
                destination.write(HEADER.pack(record * RECORD_MS, RECORD_BYTES))
                destination.write(pcm[offset:offset + RECORD_BYTES])
        records = len(pcm) // RECORD_BYTES
        manifest.append({
            "label": label,
            "name": name,
            "file": path.name,
            "source": f"{utterance}.wav",
            "repetitions": repetitions,
            "reference": " ".join([references[utterance]] * repetitions),
            "records": records,
            "duration_ms": records * RECORD_MS,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        })
    (workdir / MANIFEST).write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def verify(workdir):
    manifest = json.loads((workdir / MANIFEST).read_text(encoding="utf-8"))
    if [entry["label"] for entry in manifest] != list(range(len(PATTERNS))):
        raise ValueError("Expected SDS speech patterns with labels 0 and 1")
    for entry in manifest:
        path = workdir / f'{STREAM}.{entry["label"]}.sds'
        data = path.read_bytes()
        expected_records = entry["records"]
        stride = HEADER.size + RECORD_BYTES
        if expected_records <= 0 or len(data) != expected_records * stride:
            raise ValueError(f"{path.name} has an unexpected file size")
        for record in range(expected_records):
            if HEADER.unpack_from(data, record * stride) != (record * RECORD_MS, RECORD_BYTES):
                raise ValueError(f"{path.name} has an invalid header at record {record}")
        if hashlib.sha256(data).hexdigest() != entry["sha256"]:
            raise ValueError(f"{path.name} has an unexpected SHA-256 digest")
        print(f"{path.name}  {expected_records} records  "
              f"{expected_records * RECORD_MS / 1000:.2f} s  {entry['name']}", flush=True)


def replay(workdir, server_path):
    verify(workdir)
    if server_path is None:
        executable = shutil.which("sdsio-server")
        if executable is None:
            raise ValueError("Pass --sds-server with the SDSIO Server path.")
        server = [executable]
    else:
        server_path = server_path.resolve(strict=True)
        server = [str(server_path)]
        if server_path.suffix.lower() == ".py":
            server = [sys.executable, "-u", *server]
    started = perf_counter()
    subprocess.run(
        [*server, "--control", str(CONTROL), "--workdir", str(workdir.resolve()),
         "--playback", "--exit-after-playback", "--no-progress-info"],
        stdin=subprocess.DEVNULL, check=True, timeout=REPLAY_TIMEOUT,
    )
    print(f"SDSIO Server elapsed time {perf_counter() - started:.2f} s", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workdir", type=Path, default=WORKDIR)
    actions = parser.add_subparsers(dest="action", required=True)
    prepare_action = actions.add_parser("prepare", help="generate both patterns")
    prepare_action.add_argument("--downloads", type=Path, default=DOWNLOADS)
    actions.add_parser("verify", help="validate the files offline")
    replay_action = actions.add_parser("replay", help="play both patterns over SDS USB")
    replay_action.add_argument("--sds-server", type=Path)
    args = parser.parse_args()
    try:
        if args.action == "prepare":
            prepare(args.workdir, args.downloads)
            verify(args.workdir)
        elif args.action == "verify":
            verify(args.workdir)
        else:
            replay(args.workdir, args.sds_server)
    except subprocess.TimeoutExpired:
        parser.exit(1, f"SDS USB playback did not finish within {REPLAY_TIMEOUT} seconds.\n")
    except subprocess.CalledProcessError as error:
        parser.exit(1, f"SDSIO Server exited with status {error.returncode}.\n")
    except (OSError, ValueError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
