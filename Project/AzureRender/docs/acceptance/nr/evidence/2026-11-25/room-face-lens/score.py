"""Compare paired Player captures on depth-registered eye and skin samples."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def rgb(path):
    with Image.open(path) as image:
        return np.array(image.convert("RGB"), dtype=np.int16)


def score(original, regions, opaque_run, lens_run):
    ref = rgb(original)
    def frame(root, phase):
        image = root / phase / "frames/frame_000000.png"
        if not image.is_file():
            image = root / (phase + ".png")
        return rgb(image)
    opaque = frame(opaque_run, "base")
    before_visible = np.abs(opaque-frame(opaque_run, "hidden")).max(2) > 4
    phases = {k: frame(lens_run, k) for k in ("base", "neutral", "source", "mixed", "grid", "grid-mixed")}
    after_visible = np.abs(phases["base"]-frame(lens_run, "hidden")).max(2) > 4
    assert np.array_equal(opaque, frame(lens_run, "rollback"))
    assert np.array_equal(opaque, frame(opaque_run, "rollback"))
    phases["opaque"] = opaque
    out = {"regions": {}, "wholeFrameMeanAbsoluteRGBError": {}, "rollbackChangedPixels": 0}
    with np.load(regions, allow_pickle=False) as masks:
        for name in ("leftEye", "rightEye", "skin"):
            geometry = masks[name]
            sample = geometry & after_visible
            if name == "skin":
                sample &= before_visible
            if not sample.any():
                raise ValueError(f"Empty corrected sample: {name}")
            row = {"projected": int(geometry.sum()), "confirmedBefore": int((geometry & before_visible).sum()),
                   "confirmedAfter": int((geometry & after_visible).sum()), "scored": int(sample.sum()),
                   "sourceRGB": ref[sample].mean(0).tolist(), "phases": {}}
            for phase, image in phases.items():
                pixels = image[sample]
                row["phases"][phase] = {"mad": float(np.abs(pixels-ref[sample]).mean()),
                                         "meanRGB": pixels.mean(0).tolist()}
            out["regions"][name] = row
    for name, frame_image in phases.items():
        out["wholeFrameMeanAbsoluteRGBError"][name] = float(np.abs(frame_image-ref).mean())
    diff = np.abs(phases["base"]-opaque).max(2) > 4
    yy, xx = np.where(diff)
    out["lensChange"] = {"pixelsAbove4": int(diff.sum()),
                         "boundsInclusive": [int(xx.min()), int(yy.min()), int(xx.max()), int(yy.max())]}
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("original", "regions", "opaque_run", "lens_run"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    print(json.dumps(score(args.original, args.regions, args.opaque_run, args.lens_run), indent=2))
