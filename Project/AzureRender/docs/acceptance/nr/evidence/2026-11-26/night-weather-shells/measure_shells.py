"""Recompute source-registered window and full-frame errors for frozen and playable rooms."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "night-window-glass"))
from measure import local_peaks, regions, rgb


def evaluate(source, frames, cases, base, candidate, white, rollback):
    reference = rgb(source / "original.png")
    masks = regions(source, reference)
    original = rgb(frames / (base + ".png"))
    if not np.array_equal(original, rgb(frames / (rollback + ".png"))):
        raise ValueError("Full-frame rollback differs")
    target = rgb(frames / (candidate + ".png"))
    white_control = rgb(frames / (white + ".png"))
    responds = np.abs(target - white_control).max(2) > 4
    masks["confirmedSky"] = masks["background"] & responds
    masks["whole"] = np.ones(reference.shape[:2], dtype=bool)
    peaks = local_peaks(reference) & masks["background"]
    nearby = np.asarray(Image.fromarray(peaks.astype("uint8")).filter(ImageFilter.MaxFilter(3))) > 0
    result = {}
    for name, mask in masks.items():
        result[name] = {"pixels": int(mask.sum()), "sourceSkyPeaks": int((peaks & mask).sum()), "cases": {}}
    for name in cases:
        pixels = rgb(frames / (name + ".png"))
        strong = local_peaks(pixels)
        error = np.abs(pixels - reference).mean(2)
        change = np.abs(pixels - original).max(2)
        for key, mask in masks.items():
            result[key]["cases"][name] = {"mae": float(error[mask].mean()) if mask.any() else None,
                "changed": int((mask & (change > 0)).sum()), "strong": int((mask & strong).sum()),
                "nearSourcePeak": int((mask & strong & nearby).sum())}
    return result


def verify(archive, receipt):
    for relative, expected in receipt["files"].items():
        if hashlib.sha256((archive / relative).read_bytes()).hexdigest() != expected:
            raise ValueError(f"Archived file differs: {relative}")
    for name, section in receipt["runs"].items():
        rows = evaluate(archive / section["source"], archive / name, section["captures"], **section["controls"])
        if rows != section["regions"]:
            raise ValueError(f"Source depth, sky response or errors differ: {name}")
        print(name, rows["background"]["pixels"], rows["confirmedSky"]["pixels"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("receipt", type=Path)
    args = parser.parse_args()
    verify(args.archive, json.loads(args.receipt.read_bytes()))
