# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Generate a PNG and direct ONNX golden data for upright Latin integration."""

import argparse
from collections import deque
import json

import numpy as np
from PIL import Image, ImageDraw, ImageFont
import torch

from model import ASSETS, LOGITS, OUT, PROJECT
from quantize import VARIANTS, decode, image_tensor, reference_session, write_json


def boxes(mask):
    """Return axis-aligned boxes from 8-connected detector mask components."""
    pending = mask.copy()
    height, width = mask.shape
    result = []
    for y, x in zip(*np.nonzero(mask), strict=True):
        if not pending[y, x]:
            continue
        todo = deque([(int(y), int(x))])
        pending[y, x] = False
        xmin = xmax = x
        ymin = ymax = y
        while todo:
            row, col = todo.popleft()
            xmin, xmax = min(xmin, col), max(xmax, col)
            ymin, ymax = min(ymin, row), max(ymax, row)
            for yy in range(max(row - 1, 0), min(row + 2, height)):
                for xx in range(max(col - 1, 0), min(col + 2, width)):
                    if pending[yy, xx]:
                        pending[yy, xx] = False
                        todo.append((yy, xx))
        if xmax - xmin >= 4 and ymax - ymin >= 3:
            # Coordinates map by two, with a small margin around the text mask.
            margin = max(4, int((ymax - ymin + 1) * 0.7))
            result.append((max(0, int(xmin) * 2 - margin), max(0, int(ymin) * 2 - margin),
                           min(width * 2, int(xmax + 1) * 2 + margin),
                           min(height * 2, int(ymax + 1) * 2 + margin)))
    return sorted(result, key=lambda box: (box[1], box[0]))


def recognize_line(image, box, infer, charset):
    crop = image.convert("L").crop(box)
    width = min(320, round(48 * crop.width / crop.height))
    resized = crop.resize((max(1, width), 48), Image.Resampling.BILINEAR)
    canvas = Image.new("L", (320, 48), 255)
    canvas.paste(resized)
    data = image_tensor(canvas)[None, None].mul(2).sub(1)
    return decode(infer(data), charset)


@torch.no_grad()
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--variant", choices=VARIANTS, help="Also check a saved PyTorch variant")
    variant = parser.parse_args().variant
    torch.set_num_threads(2)
    fixtures = OUT / "fixture"
    fixtures.mkdir(parents=True, exist_ok=True)
    image_path = fixtures / "upright_latin.png"
    expected = ["Hello OCR", "Line 123", "Receipt 42"]
    if not image_path.exists():
        image = Image.new("RGB", (320, 320), "white")
        draw = ImageDraw.Draw(image)
        font = ImageFont.truetype("arial.ttf", 32)
        for i, text in enumerate(expected):
            draw.text((32, 36 + 72 * i), text, font=font, fill="black")
        image.save(image_path)
    with Image.open(image_path) as png:
        image = png.convert("RGB")
    (fixtures / "upright_latin.rgb888").write_bytes(image.tobytes())
    data = image_tensor(image).permute(2, 0, 1).unsqueeze(0)
    threshold = json.loads((ASSETS / "det.meta.json").read_text(encoding="utf-8"))["thresh"]
    charset = json.loads((ASSETS / "rec_latin.charset.json").read_text(encoding="utf-8"))
    if variant:
        from quantize import load_quantized_program

        models = {}
        for name in ("detect", "recognize"):
            settings = {"graph": f"model/cache/{variant}/{name}.pt2",
                        "safetensors": f"model/cache/{variant}/{name}.safetensors"}
            models[name] = load_quantized_program("ethos-u85-256", PROJECT, settings).module()
        prob = models["detect"](data).numpy()
        infer = lambda crop: models["recognize"](crop).numpy()
        report = f"{variant}.json"
    else:
        det, rec = reference_session("detect"), reference_session("recognize")
        prob = det.run(None, {"x": data.numpy()})[0]
        infer = lambda crop: rec.run([LOGITS], {"x": crop.numpy()})[0]
        np.save(fixtures / "upright_latin.prob.npy", prob)
        report = "golden.json"
    lines = []
    for box in boxes(prob[0, 0] >= threshold):
        text = recognize_line(image, box, infer, charset)
        lines.append({"box_xyxy_exclusive": box, "text": text})
    result = {"image": image_path.name, "detector_threshold": threshold,
              "expected": expected, "lines": lines}
    write_json(fixtures / report, result)
    print(json.dumps(result, indent=2))
    if [line["text"] for line in lines] != expected:
        raise SystemExit("OCR pipeline disagrees with the fixture text")


if __name__ == "__main__":
    main()
