"""Recompute room reception scores from archived full frames and depth-registered masks."""
import argparse
from hashlib import sha256
import json
from pathlib import Path

import numpy as np
from PIL import Image


def verify(directory, row):
    def image(name):
        path = directory / (name + ".png")
        expected = row["original"] if name == "original" else row["captures"][name]["frame"]
        if sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError(f"Unexpected frame {name}")
        with Image.open(path) as source:
            return np.array(source.convert("RGB"), dtype=np.int16)

    original = image("original")
    frames = {key: image(key) for key in row["captures"]}
    baseline = frames["base"]
    assert np.array_equal(baseline, frames["rollback"])
    path = directory / "regions.npz"
    if sha256(path.read_bytes()).hexdigest() != row["regionMask"]:
        raise ValueError("Unexpected registration masks")
    with np.load(path, allow_pickle=False) as source:
        regions = {key: source[key] for key in ("hair", "eye", "skin")}
    hair = regions["hair"]
    for visible, hidden in (("base", "baseHidden"), ("local", "localHidden")):
        hair &= np.abs(frames[visible] - frames[hidden]).max(2) > 4
    regions["brightHair"] = hair & (original.mean(2) >= 128)
    regions["darkHair"] = hair & (original.mean(2) <= 50)
    regions["frame"] = np.ones_like(hair)
    outside = np.ones_like(hair)
    x0, y0, x1, y1 = row["projectedBoundsExclusive"]
    outside[y0:y1, x0:x1] = False
    regions["outsideProjectedBox"] = outside
    selected = frames[row["selected"]["phase"]]
    assert np.array_equal(selected[outside], baseline[outside])
    for name, mask in regions.items():
        target = row["regions"][name]
        assert int(mask.sum()) == target["pixels"]
        for phase, expected in target["error"].items():
            error = np.abs(frames[phase][mask] - original[mask]).mean()
            assert np.isclose(error, expected, rtol=0, atol=1e-10), (name, phase)
        for phase, expected in target["changedAbove4"].items():
            changed = np.abs(frames[phase][mask] - baseline[mask]).max(1) > 4
            assert int(changed.sum()) == expected, (name, phase)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    receipt = json.loads(Path(__file__).with_name("room-reception.json").read_bytes())
    for weather, row in receipt["weather"].items():
        verify(args.archive / weather, row)
        print(weather, "verified")
