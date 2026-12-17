# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Prepare LCD-sized RGB565 replay patterns and read captured OCR text."""

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageOps

from view_sds_text import HEADER, read_text


IMAGE_SIZE = (800, 480)
INPUT_NAME = "OCRia_In.0.sds"
SAMPLE_LINES = ("OCR on Ethos", "Raw SDS pixels", "Text line test")
# A row gives the text, font file, pixel size, and upper-left position.
PATTERNS = {
    "0": (
        (SAMPLE_LINES[0], "arialbd.ttf", 44, 64, 64),
        (SAMPLE_LINES[1], "arial.ttf", 34, 80, 190),
        (SAMPLE_LINES[2], "ariali.ttf", 30, 94, 340),
    ),
    "serif": (
        ("Field Notes", "timesbi.ttf", 52, 95, 45),
        ("Autumn survey", "times.ttf", 36, 130, 196),
        ("Café 42", "timesi.ttf", 29, 158, 345),
    ),
    "mono": (
        ("SYSTEM LOG", "consolab.ttf", 42, 96, 35),
        ("Unit 07 ready", "consola.ttf", 34, 112, 156),
        ("Speed 125", "consola.ttf", 26, 125, 275),
        ("Code 42", "consolab.ttf", 22, 134, 393),
    ),
    "mixed": (
        ("Office sample", "arialbd.ttf", 55, 175, 38),
        ("A line across two tiles", "timesi.ttf", 37, 226, 157),
        ("Right edge", "consolab.ttf", 28, 602, 284),
        ("Small text 24", "arial.ttf", 24, 42, 417),
    ),
    "dense": (
        ("Morning inspection", "arialbd.ttf", 27, 36, 26),
        ("Line 01  Intake clear", "consola.ttf", 23, 42, 65),
        ("Line 02  Check cover", "consola.ttf", 23, 42, 101),
        ("Set the dial to zero", "arial.ttf", 23, 42, 137),
        ("Test valve B", "timesbi.ttf", 28, 46, 173),
        ("Record the pilot light", "ariali.ttf", 24, 48, 209),
        ("Pressure 125", "consolab.ttf", 25, 52, 245),
        ("Hold for 10 seconds", "arial.ttf", 23, 54, 281),
        ("Seal checked", "times.ttf", 26, 58, 317),
        ("Return to startup", "ariali.ttf", 24, 60, 353),
        ("Status 04  READY", "consolab.ttf", 24, 62, 389),
        ("End of report", "timesbi.ttf", 26, 64, 425),
    ),
    "blank": (),
}
BURSTS = {
    "burst": ("0", "serif", "mono", "mixed") * 2,
    "dense-burst": ("dense",) * 12,
}
BURST_INTERVAL_MS = 333


def sds_label(name: str) -> str:
    """Keep named patterns discoverable by the VS Code SDS Media Viewer."""
    return name if name == "0" else f"{name}.0"


def create_sample(path: Path, rows=PATTERNS["0"], font_dir: Path | None = None) -> None:
    """Draw an original Latin-script PNG with known text and placement."""
    image = Image.new("RGB", IMAGE_SIZE, "white")
    draw = ImageDraw.Draw(image)
    for text, filename, size, x, y in rows:
        font_path = font_dir / filename if font_dir is not None else filename
        font = ImageFont.truetype(font_path, size)
        draw.text((x, y), text, font=font, fill="black", anchor="lt")
    image.save(path)


def image_payload(path: Path) -> bytes:
    """Letterbox decoded pixels on white and pack them in LCD byte order."""
    with Image.open(path) as source:
        picture = ImageOps.exif_transpose(source).convert("RGBA")
        picture = ImageOps.contain(picture, IMAGE_SIZE, Image.Resampling.LANCZOS)
    white = Image.new("RGBA", IMAGE_SIZE, "white")
    x = (IMAGE_SIZE[0] - picture.width) // 2
    y = (IMAGE_SIZE[1] - picture.height) // 2
    white.alpha_composite(picture, (x, y))

    red, green, blue = np.asarray(white.convert("RGB"), dtype=np.uint16).transpose(2, 0, 1)
    rgb565 = (red >> 3) << 11 | (green >> 2) << 5 | (blue >> 3)
    return rgb565.astype("<u2", copy=False).tobytes()


def write_picture(image: Path, output: Path) -> Path:
    """Write a single RGB565 frame at the start of a replay pattern."""
    payload = image_payload(image)
    with output.open("wb") as stream:
        stream.write(HEADER.pack(0, len(payload)))
        stream.write(payload)
    return output


def prepare(workdir: Path, image: Path | None, font_dir: Path | None = None) -> list[Path]:
    """Generate all fixtures, or convert a supplied image for the example step."""
    workdir.mkdir(parents=True, exist_ok=True)
    if image is not None:
        return [write_picture(image, workdir / INPUT_NAME)]

    outputs = []
    expected = {}
    for label, rows in PATTERNS.items():
        source = workdir / ("example.png" if label == "0" else f"{label}.png")
        create_sample(source, rows, font_dir)
        output = write_picture(source, workdir / f"OCRia_In.{sds_label(label)}.sds")
        outputs.append(output)
        expected[label] = {
            "input": output.name,
            "frames": [{"image": source.name, "timeslot_ms": 0,
                        "lines": [text for text, *_ in rows]}],
        }

    for name, labels in BURSTS.items():
        burst = workdir / f"OCRia_In.{sds_label(name)}.sds"
        frames = []
        with burst.open("wb") as stream:
            for index, label in enumerate(labels):
                frame = expected[label]
                payload = (workdir / frame["input"]).read_bytes()[HEADER.size:]
                timeslot = index * BURST_INTERVAL_MS
                stream.write(HEADER.pack(timeslot, len(payload)))
                stream.write(payload)
                frames.append({**frame["frames"][0], "timeslot_ms": timeslot})
        outputs.append(burst)
        expected[name] = {"input": burst.name, "frames": frames}
    (workdir / "expected_text.json").write_text(
        json.dumps(expected, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    return outputs


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    playback = commands.add_parser("prepare", help="generate the LCD-sized SDS test patterns")
    playback.add_argument("--image", type=Path, help="use a custom image for the example step")
    playback.add_argument("--workdir", type=Path, default=Path(__file__).with_name("out"))
    playback.add_argument("--font-dir", type=Path,
                          help="directory with Arial, Times New Roman and Consolas fonts")
    capture = commands.add_parser("read-text", help="print recorded UTF-8 text")
    capture.add_argument("recording", type=Path)
    args = parser.parse_args()

    try:
        if args.action == "prepare":
            for path in prepare(args.workdir, args.image, args.font_dir):
                print(path)
        else:
            for timeslot, message in read_text(args.recording):
                print(f"[{timeslot} ms] {message.rstrip()}")
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
