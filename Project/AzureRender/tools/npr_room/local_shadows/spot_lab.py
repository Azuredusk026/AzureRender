"""Check spot shadows in the public orthographic light laboratory."""
import argparse
import json
from pathlib import Path
import subprocess

import numpy as np
from PIL import Image

from tools.native_render.light_lab import generate


def prepare(root, x, enabled):
    generate(root, "spot")
    path = root / "level.azurelevel"
    scene = json.loads(path.read_bytes())
    scene["lights"][0]["shape"].update(innerCone=.65, outerCone=.85)
    scene["lights"][0]["radius"] = 4.
    nodes = {node["id"]: node for node in scene["nodes"]}
    nodes["camera"]["components"]["azure.camera"]["data"]["orthographicHeight"] = 3.
    nodes["light"]["components"]["azure.object-shadow"] = dict(
        type="azure.object-shadow", version=1,
        data=dict(enabled=enabled, center=[0., 0., 0.], halfExtents=[1., 1., 1.],
                  normalBias=.0025, lightBias=.0015, filterRadiusX=1., filterRadiusY=1., atlasPage=8))
    scene["nodes"].append(dict(id="caster", resourceId="plane", components={
        "azure.transform": dict(type="azure.transform", version=1,
                                data=dict(translation=[x, 0, 1], scale=[.025, .055, .025]))}))
    path.write_text(json.dumps(scene, indent=2) + "\n", encoding="utf8")


def verify(output):
    readings = {}
    for tag in ("right", "control", "left"):
        folder = output / ("lab-" + tag) / "frames"
        metadata = json.loads((folder / "capture_manifest.json").read_bytes())
        if metadata["objectShadowPages"] != int(tag != "control"):
            raise ValueError(f"Unexpected atlas use in {tag}")
        with Image.open(folder / "frame_000000.png") as im:
            rgb = np.asarray(im.convert("RGB"))
        if rgb.shape != (512, 512, 3):
            raise ValueError("Expected a square 512 pixel capture")
        readings[tag] = [float(rgb[232:280, x-16:x+16].mean()) for x in (112, 256, 400)]
    reference = np.array(readings["control"])
    if reference.min() < 20:
        raise ValueError("Underexposed light fixture")
    for tag, shadow in (("left", 0), ("right", 2)):
        sample = np.array(readings[tag])
        stable = np.arange(3) != shadow
        if sample[shadow] > reference[shadow]*.1 or np.max(abs(sample[stable]-reference[stable])) > 1:
            raise ValueError(f"Incorrect spotlight projection in {tag}")
    return readings


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("resources", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    for name, location, on in (("right", .42, True), ("control", .42, False), ("left", -.42, True)):
        trial = args.output.resolve() / ("lab-" + name)
        prepare(trial / "scene", location, on)
        subprocess.run([args.player.resolve(), "--project", trial / "scene/lab.azureproject",
                        "--resource-root", args.resources.resolve(), "--save-root", trial / "save",
                        "--width", "512", "--height", "512", "--headless", "--qa-camera", "scene",
                        "--qa-light", "scene", "--fixed-frame-step", "--capture-frames", "1",
                        "--capture-dir", trial / "frames"], cwd=trial, check=True)
    print(verify(args.output))
