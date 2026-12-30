"""Compare material RGB keys, post-interpolation transfer and an unchanged baked swatch."""
from __future__ import annotations

import argparse
import hashlib
import math
import os
from pathlib import Path
import re
import subprocess

import numpy as np
from PIL import Image

from test_stylized_toon_gpu import build, read, write


def renderer_rows(folder, gltf):
    # Four copies of the very same renderer share textures and material slots.
    color = "azure.material-emission"
    transform = "azure.transform"
    renderable = "azure.renderable"

    def component(kind, **data):
        return dict(type=kind, version=1, data=data)

    def emission(**data):
        return component(color, slot="lamp", **data)

    extras = gltf["materials"][0]["extras"]
    extras["azureSlotId"] = "lamp"
    track = extras["azureRenderMaterial"]["stylizedToon"]["emissionColorTrack"]
    track.update(binding="renderer", restColor=[1, .5, 0])
    level = read(folder / "level.azurelevel")
    nodes = level["nodes"]
    first = next(n for n in nodes if n["id"] == "plane")
    first.setdefault("components", {})[color] = emission(playColorTrack=True)
    for row in range(1, 4):
        parts = {transform: component(transform, translation=[0, -2 * row, 0])}
        if row == 2:
            parts[color] = emission(gain=.25)
        nodes.append(dict(id=f"copy-{row}", resourceId=first["resourceId"], components=parts))
    nodes.append(dict(id="controller", components={
        color: emission(targetNode="copy-1", playColorTrack=True, trackStartSeconds=.125)}))
    nodes.append(dict(id="hidden", resourceId=first["resourceId"], components={
        renderable: component(renderable, visible=False),
        color: emission(targetNode="copy-3", playColorTrack=True, gain=0)}))
    write(folder / "level.azurelevel", level)


def configure(folder, instances=False):
    build(folder, baked=True)
    gltf = read(folder / "plane.gltf")
    tracks = [
        dict(colorSpace="srgb", interpolation="linear", loop=False,
             keys=[dict(time=0, value=[1, 0, .5]), dict(time=.25, value=[0, 1, .5])]),
        dict(colorSpace="linear", interpolation="step", loop=True, offsetSeconds=-.0625,
             keys=[dict(time=0, value=[.25, 0, 0]), dict(time=.125, value=[0, .5, 0]),
                   dict(time=.25, value=[.25, 0, 0])]),
        dict(colorSpace="linear", interpolation="cubicSpline", loop=True,
             keys=[dict(time=0, value=[1, 1, 0], inSlope=[0]*3, outSlope=[0, 0, 4]),
                   dict(time=.25, value=[1, 1, 1], inSlope=[0, 0, 2], outSlope=[0]*3)]),
    ]
    for material, track in zip(gltf["materials"][:3], tracks, strict=True):
        material["extras"]["azureLightmap"]["intensity"] = 0
        if "emissiveTexture" not in material:
            material["emissiveFactor"] = [1, 1, 1]
        material["extras"]["azureRenderMaterial"]["stylizedToon"]["emissionColorTrack"] = track
    if instances:
        renderer_rows(folder, gltf)
    write(folder / "plane.gltf", gltf)


def expected(frame, instances=False):
    # The game interpolates poses one 60 Hz simulation step behind its accumulated time.
    seconds = max(0, frame / 16 - 1 / 60)
    a = min(1, seconds * 4)
    tint = [1 - a, a, .5]
    step = [137, 0, 0] if (seconds - .0625) % .25 < .125 else [0, 188, 0]
    t = (seconds % .25) * 4
    # Simplified Hermite polynomial for slopes 4 and 2 over one quarter second.
    blue = .25 * (t + .5 * t * t - .5 * t**3)
    encoded = 12.92 * blue if blue <= .0031308 else 1.055 * blue**(1 / 2.4) - .055
    row = [[v * 255 for v in tint], step, [0, 0, encoded * 255], [188, 137, 137]]
    if not instances:
        return np.array(row)
    shift = min(1, (seconds - .125) * 4)
    rest = [255, 127.5, 0]
    second = rest if seconds < .125 else [255 * (1 - shift), 255 * shift, 127.5]
    return np.array(row + [second, *row[1:]] + [[137, 65, 0], *row[1:]] + [rest, *row[1:]])


def run(player, output, fixed, instances=False):
    configure(output, instances)
    command = [str(player), "--project", str(output / "lab.azureproject"), "--headless",
               "--width", "256", "--height", "256", "--fixed-frame-step", "--capture-fps", "16",
               "--capture-dir", str(output / "frames"), "--capture-frames", "6",
               "--qa-camera", "scene", "--qa-light", "scene", "--disable-pipeline-inspection",
               "--runtime-report", str(output / "runtime.json")]
    if fixed:
        command += ["--disable-bindless", "--disable-parallel-recording"]
    write(output / "command.json", command)
    with (output / "player.log").open("w", encoding="utf-8") as log:
        subprocess.run(command, check=True, cwd=output, stdout=log, stderr=subprocess.STDOUT,
                       timeout=65, env={**os.environ, "AZURERENDER_PIPELINE_CHECKPOINTS": "1"})
    log = (output / "player.log").read_text(encoding="utf-8", errors="replace")
    assert not re.search(r"VUID-|SYNC-HAZARD|Validation Error|\[error\]", log, re.I)
    assert "Allocator after unload: buffers=0 images=0" in log
    report = read(output / "runtime.json")
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert read(output / "frames/capture_manifest.json")["capturedFrames"] == 6
    samples = []
    for i in range(6):
        frame = output / "frames" / f"frame_{i:06d}.png"
        rgb = np.asarray(Image.open(frame).convert("RGB"))
        assert rgb.shape == (256, 256, 3)
        centers = (32, 96, 160, 224)
        rows = centers if instances else centers[:1]
        colors = np.stack([rgb[y-3:y+3, x-3:x+3] for y in rows for x in centers])
        target = expected(i, instances)
        error = float(np.max(np.abs(colors - target[:, None, None, :])))
        samples.append(dict(frame=i, sha256=hashlib.sha256(frame.read_bytes()).hexdigest(),
                            expected=target.tolist(), observed=colors[:, 3, 3].tolist(), error=error))
    worst = max(q["error"] for q in samples)
    write(output / "samples.json", dict(fixed=fixed, player=hashlib.sha256(player.read_bytes()).hexdigest(),
                                       steps=report["fixedSteps"], samples=samples, maximum=worst))
    assert report["fixedSteps"] == 18
    assert math.isfinite(worst) and worst <= 2, samples
    print(f"Verified {sum(len(s['observed']) for s in samples)} patches. Peak error {worst:.3f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--fixed", action="store_true")
    parser.add_argument("--instances", action="store_true")
    options = parser.parse_args()
    run(options.player.resolve(), options.output.resolve(), options.fixed, options.instances)
