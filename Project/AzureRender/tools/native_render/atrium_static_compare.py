"""Compare two registered RGB stills with integer, half-open regions from a JSON file."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image

from npr_room.room_frame_metrics import frame_metrics


def load_rgb(path):
    with Image.open(path) as image:
        if image.mode not in {"RGB", "RGBA"}:
            raise ValueError("Expected RGB or RGBA color output")
        # Backbuffer alpha is not coverage. Preserve the stored display channels.
        return np.array(image.convert("RGB"))


def median_light(rgb):
    x = rgb.astype(np.float64) / 255
    linear = np.where(x <= .04045, x / 12.92, ((x + .055) / 1.055) ** 2.4)
    return float(np.median(linear @ [.2126, .7152, .0722]))


def compare(reference, sample, regions):
    if reference.shape != sample.shape:
        raise ValueError("Resolution mismatch")
    if not isinstance(regions, dict) or not regions:
        raise ValueError("Expected named pixel bounds")
    height, width = reference.shape[:2]
    result = {}
    for name, bounds in regions.items():
        if not isinstance(bounds, list) or len(bounds) != 4 or any(type(n) is not int for n in bounds):
            raise ValueError(f"Invalid pixel bounds for {name}")
        x, y, right, bottom = bounds
        if not (0 <= x < right <= width and 0 <= y < bottom <= height):
            raise ValueError(f"Outside frame for {name}")
        a = reference[y:bottom, x:right]
        b = sample[y:bottom, x:right]
        before, after = median_light(a), median_light(b)
        result[name] = dict(frame_metrics(a, b), bounds=bounds,
                            referenceMedianLinear=before, sampleMedianLinear=after,
                            relativeError=abs(after - before) / before if before else None)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("reference", "sample", "regions"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    a, b = load_rgb(args.reference), load_rgb(args.sample)
    hashes = {name: hashlib.sha256(path.read_bytes()).hexdigest() for name, path in vars(args).items()}
    result = compare(a, b, json.loads(args.regions.read_bytes()))
    print(json.dumps(dict(schemaVersion=1, sha256=hashes, regions=result), indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
