"""Compare the City mesh in the running room across both fog bindings."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from measure_city import fog_comparison, register, rgb, score


def measure(archive):
    directory = archive / "playable"
    refs = [rgb(archive / (label + ".png")) for label in ("20-City", "13-Night", "25-FerrisWheel")]
    level = json.loads((directory / "registration-level.json").read_bytes())
    camera = json.loads((archive / "registration-camera.json").read_bytes())
    region = register(level, archive / "registered-city.glb", camera, (2078, 1169), refs)
    original = rgb(directory / "uncropped.png")
    if not np.array_equal(original, rgb(directory / "restore-source.png")):
        raise ValueError("Source view rollback differs")
    phases = ("base", "no-emission")
    regions = score(directory, refs[0], region, phases)
    before_off = rgb(directory / "uncropped-off.png")
    cropped = rgb(directory / "base.png")
    off = rgb(directory / "off.png")
    comparison = fog_comparison(refs[0], region, original, before_off, cropped, off)
    visible = region & (np.abs(cropped - off).max(2) > 4)
    states = {}
    for label, reference in zip(("City", "Night", "FerrisWheel"), refs):
        states[label] = {k: float(np.abs(image[visible] - reference[visible]).mean())
                         for k, image in (("visible", cropped), ("hidden", off))}
    return {"registeredPixels": int(region.sum()), "regions": regions,
            "samePixelsFog": comparison, "windowReferences": states}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    archive = parser.parse_args().archive
    receipt = json.loads(Path(__file__).with_name("playable.json").read_bytes())
    for case, capture in receipt["captures"].items():
        frame = archive / "playable" / (case + ".png")
        if hashlib.sha256(frame.read_bytes()).hexdigest() != capture["frame"]:
            raise ValueError(f"Frame fingerprint differs: {case}")
    result = measure(archive)
    if result != receipt["scores"]:
        raise ValueError("Playable room scores differ")
    print(json.dumps(result["samePixelsFog"]))
