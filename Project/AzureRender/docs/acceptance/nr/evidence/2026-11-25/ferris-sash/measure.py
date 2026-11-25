"""Measure registered right-window masks and paired wheel visibility in sRGB8."""
import argparse
from hashlib import sha256
import json
from pathlib import Path

import numpy as np
from PIL import Image


def rgb(path, resize=False):
    with Image.open(path) as original:
        image = original.convert("RGB")
        if resize:
            image = image.resize((1280, 720), Image.Resampling.LANCZOS)
        if image.size != (1280, 720):
            raise ValueError(f"Unexpected reference extent: {image.size}")
        return np.array(image, dtype=np.int16)


def measure(reference_dir, captures, projection):
    def reference(case):
        path, = reference_dir.glob(f"{case:02}-*.png")
        return rgb(path, True)

    def frame(name):
        return rgb(captures / name / "frames/frame_000000.png")

    reference_image = reference(25)
    background = np.median(np.stack([reference(case) for case in (0, 3, 8, 15, 20, 21, 23, 24, 26, 28)]), axis=0)
    y, x = np.mgrid[:720, :1280]
    roi = (x >= 668) & (((x < 980) & (y < 145)) | ((x < 750) & (y < 266)))
    red, green, blue = reference_image.transpose(2, 0, 1)
    paint = roi & ((reference_image - background).mean(2) > 18) & (blue > 60) & (red > green * .92)
    # A second original frame confirms the sash independently of the wheel.
    sash = (x >= 698) & (x < 716) & (y < 250)
    control = reference(24)
    sash &= np.abs(reference_image - control).max(2) <= 3
    sky = roi & ~paint & (np.abs(reference_image-[38, 66, 84]).max(2) <= 3)
    sky &= np.abs(reference_image-control).max(2) <= 3
    height, width = 290, 360
    parts = np.load(projection, allow_pickle=False)["parts"]
    if parts.shape != (3, height, width):
        raise ValueError("Unexpected wheel projection extent")
    labels = np.zeros((3, 720, 1280), bool)
    labels[:, :height, 650:650+width] = parts
    shared_paint = paint & ~sash & (labels.sum(0) == 1)
    result = {"paintPixels": int(paint.sum()), "sashPixels": int(sash.sum()), "skyPixels": int(sky.sum()), "pairs": {}}
    for name in ("closed", "open", "light", "grade", "light-grade", "light-grade-fog", "light-grade-fog-sky"):
        if name not in ("closed", "open") and not (captures / (name + "-off") / "receipt.json").exists():
            continue
        image = frame(name)
        delta = np.abs(image - frame(name + "-off")).max(2)
        visible = delta > 4
        sample = {"windowMeanAbsoluteRGBError": float(np.abs(image[roi]-reference_image[roi]).mean()),
                  "skyMeanAbsoluteRGBError": float(np.abs(image[sky]-reference_image[sky]).mean()),
                  "visibleBehindSash": int((visible & sash).sum()),
                  "sashMaximumToggleDelta": int(delta[sash].max()),
                  "visiblePaintPixels": int((paint & visible).sum()),
                  "coverageIoU": float((paint & visible).sum() / ((paint | visible) & roi).sum())}
        for part, label in enumerate(("rim", "gondola", "base")):
            mask = shared_paint & labels[part]
            if mask.any():
                sample[label] = {"pixels": int(mask.sum()),
                                 "meanAbsoluteRGBError": float(np.abs(image[mask] - reference_image[mask]).mean()),
                                 "sourceRGB": reference_image[mask].mean(0).tolist(),
                                 "playerRGB": image[mask].mean(0).tolist()}
        result["pairs"][name] = sample
    assert np.array_equal(frame("closed"), frame("rollback"))
    assert result["pairs"]["open"]["visibleBehindSash"] < result["pairs"]["closed"]["visibleBehindSash"]
    result["rollbackPixelDifferences"] = 0
    result["frames"] = {p.parent.parent.name: sha256(p.read_bytes()).hexdigest()
                        for p in sorted(captures.glob("*/frames/frame_000000.png"))}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("reference_dir", "captures", "projection"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    print(json.dumps(measure(args.reference_dir, args.captures, args.projection), indent=2))
