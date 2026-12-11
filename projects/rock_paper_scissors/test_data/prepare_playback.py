# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Stage the ModelNova SDS recordings and PNG playback fixtures locally."""

import argparse
from pathlib import Path
from shutil import copyfile

from PIL import Image

from verify_sds import HEADER, SCORES, records


RECORDING_LABELS = ("0", "rock.1", "rock.2", "rock.3")
IMAGE_NAMES = ("Paper", "Rock", "Scissors")
IMAGE_SIZE = (224, 224)
FRAME_BYTES = IMAGE_SIZE[0] * IMAGE_SIZE[1] * 3
PERIOD_MS = 120
FRAMES_PER_IMAGE = 25
WORKDIR = Path(__file__).resolve().parent / "sds_run"


def read_image(path):
    """Read the classifier's RGB888 input without changing the source pixels."""
    with Image.open(path) as image:
        if image.format != "PNG" or image.size != IMAGE_SIZE or image.mode != "RGB":
            raise ValueError(f"{path}: expected a 224 × 224 RGB PNG")
        return image.tobytes()


def stage_fixtures(recordings, dataset):
    files = []
    previous = None
    for label in RECORDING_LABELS:
        input_file = recordings / f"ML_In.{label}.sds"
        reference = recordings / f"ML_Out.{label}.sds"
        timeslots = [time for time, _ in records(input_file, FRAME_BYTES)]
        if not timeslots or timeslots != [time for time, _ in records(reference, SCORES.size)]:
            raise ValueError(f"{input_file} and {reference}: expected matching nonempty timeslots")
        # Test 1 concatenates three streams. SDSIO Server splits the recorded
        # outputs at the first input timeslot of each label.
        if label in ("0", "rock.1"):
            previous = None
        for time in timeslots:
            if previous is not None and time <= previous:
                raise ValueError(f"{input_file}: timeslot {time} does not follow {previous}")
            previous = time
        files.extend((input_file, reference))

    images = [read_image(dataset / f"{name}.png") for name in IMAGE_NAMES]
    WORKDIR.mkdir(exist_ok=True)
    (WORKDIR / "flag_validation").mkdir(exist_ok=True)
    for source in files:
        destination = WORKDIR / source.name
        if source.resolve() != destination.resolve():
            copyfile(source, destination)
    copyfile(WORKDIR / "ML_In.0.sds", WORKDIR / "ML_In.1.sds")

    timeslot = 0
    for name, pixels in zip(IMAGE_NAMES, images):
        # The VS Code SDS view requires a numeric suffix on each recording label.
        path = WORKDIR / f"ML_In.dataset.{name.lower()}.0.sds"
        with path.open("wb") as stream:
            # Give each image a visible hold and keep timeslots continuous
            # across labels so output captures split at the same boundaries.
            for _ in range(FRAMES_PER_IMAGE):
                stream.write(HEADER.pack(timeslot, FRAME_BYTES))
                stream.write(pixels)
                timeslot += PERIOD_MS


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recordings", type=Path, help="ModelNova AppKit-E8_USB/SDS_Recordings directory")
    parser.add_argument("dataset", type=Path, help="ModelNova RPS_cls_dataset directory")
    args = parser.parse_args()
    try:
        stage_fixtures(args.recordings, args.dataset)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Prepared playback fixtures in {WORKDIR}")


if __name__ == "__main__":
    main()
