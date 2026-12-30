"""Check directional response, COLOR_0 and ordered coverage on a physical raster."""
from __future__ import annotations

import engine_paths  # noqa: F401
import argparse
import base64
import copy
import hashlib
import io
import os
from pathlib import Path
import re
import struct
import subprocess

import numpy as np
from PIL import Image

from native_render.light_lab import generate
from test_stylized_toon_gpu import read, write


def configure(folder):
    generate(folder, "directional-back")
    level = read(folder / "level.azurelevel")
    level["lights"][0].update(color=[.3, .4, 0], intensity=1)
    write(folder / "level.azurelevel", level)
    model = read(folder / "plane.gltf")
    plane = model["meshes"][0]
    model.update(images=[], textures=[], meshes=[], materials=[], nodes=[])
    data = model["buffers"][0]
    prefix, uri = data["uri"].split(",", 1)
    blob = base64.b64decode(uri)
    colors = struct.pack("<16f", *(v for u, w in [(0, 0), (1, 0), (1, 1), (0, 1)]
                                  for v in (u, w, .25, .25)))
    index = len(model["accessors"])
    model["accessors"].append(dict(bufferView=len(model["bufferViews"]), componentType=5126,
                                   type="VEC4", count=4))
    model["bufferViews"].append(dict(buffer=0, byteOffset=len(blob), byteLength=len(colors)))
    data.update(byteLength=len(blob) + len(colors),
                uri=prefix + "," + base64.b64encode(blob + colors).decode())

    def add(name, *, vertex=False, alpha=None, emit=None, background=False, **controls):
        i = len(model["materials"])
        pbr = {"baseColorFactor": [0, 0, 1, 1] if background else [1] * 4}
        profile = {"schemaVersion": 2, "class": "environment",
                   "environmentUnlit": dict(schemaVersion=1, **controls)}
        material = dict(name=name, pbrMetallicRoughness=pbr, extras=dict(azureRenderMaterial=profile))
        if emit is not None:
            material["emissiveFactor"] = emit
        if alpha is not None:
            png = io.BytesIO()
            Image.new("RGBA", (1, 1), (255, 255, 255, alpha)).save(png, format="PNG")
            uri = "data:image/png;base64," + base64.b64encode(png.getvalue()).decode()
            pbr["baseColorTexture"] = dict(index=len(model["textures"]))
            model["textures"].append(dict(source=len(model["images"])))
            model["images"].append(dict(uri=uri))
            material.update(alphaMode="MASK", alphaCutoff=1 if "ditherFade" in controls else .5)
        model["materials"].append(material)
        mesh = copy.deepcopy(plane)
        primitive = mesh["primitives"][0]
        if vertex:
            primitive["attributes"]["COLOR_0"] = index
        primitive["material"] = i
        model["meshes"].append(mesh)
        node = dict(mesh=i, translation=[0, 0, -.5]) if background else dict(
            mesh=i, scale=[.25] * 3, translation=[2 * (i % 4) - 3, 3 - 2 * (i // 4), 0])
        model["nodes"].append(node)

    add("normalized")
    add("raw", normalizeLight=0)
    add("mixed", lightMix=.7, vertexColor=True)
    add("bright", baseIntensity=1.5)
    add("vertex", vertex=True, vertexColor=True, lightMix=0)
    add("ignored", vertex=True, vertexColor=False)
    add("emissive", emit=[0, 0, .25], vertex=True, vertexColor=True)
    add("pass", alpha=128)
    add("reject", alpha=127)
    for i in range(5):
        add("step" + str(i), alpha=255, ditherFade=i / 4)
    add("texture", alpha=128, ditherFade=.5)
    add("vertexMask", alpha=255, ditherFade=.5, vertex=True, vertexColor=True)
    # The rear plane makes incorrect early depth writes visible as holes.
    add("backdrop", lightMix=0, background=True)
    model["scenes"][0]["nodes"] = list(range(len(model["nodes"])))
    write(folder / "plane.gltf", model)
    return [m["name"] for m in model["materials"][:-1]]


def expected():
    y, x = np.indices((48, 48))
    gradient = np.stack([(x + 8.5) / 64, 1 - (y + 8.5) / 64, np.full_like(x, .25, float)], axis=-1)
    # Independent 4x4 table, indexed by row then column in framebuffer coordinates.
    ranks = np.array([[1, 13, 4, 16], [9, 5, 12, 8], [3, 15, 2, 14], [11, 7, 10, 6]])
    thresholds = (17 - ranks[y % 4, x % 4]) / 17
    light = np.array([.6, .8, 0])
    blue = [0, 0, 1]
    patches = [light, [.3, .4, 0], [.72, .86, .3], [.9, 1, 0], gradient, light,
               gradient * light + [0, 0, .25], light, blue]
    for amount, base in [(i / 4, light) for i in range(5)] + [(64 / 255, light), (.5, gradient * light)]:
        patches.append(np.where((amount >= thresholds)[..., None], base, blue))
    linear = np.stack([np.broadcast_to(v, (48, 48, 3)) for v in patches])
    return 255 * np.where(linear <= .0031308, 12.92 * linear, 1.055 * linear**(1 / 2.4) - .055)


def run(player, output, fixed):
    names = configure(output)
    cmd = [str(player), "--project", str(output / "lab.azureproject"), "--headless",
           "--width", "256", "--height", "256", "--fixed-frame-step", "--capture-fps", "16",
           "--capture-dir", str(output / "frames"), "--capture-frames", "2",
           "--qa-camera", "scene", "--qa-light", "scene", "--disable-pipeline-inspection",
           "--runtime-report", str(output / "runtime.json")]
    if fixed:
        cmd += ["--disable-bindless", "--disable-parallel-recording"]
    write(output / "command.json", cmd)
    with (output / "player.log").open("w", encoding="utf-8") as log:
        subprocess.run(cmd, check=True, cwd=output, stdout=log, stderr=subprocess.STDOUT,
                       timeout=65, env={**os.environ, "AZURERENDER_PIPELINE_CHECKPOINTS": "1"})
    log = (output / "player.log").read_text(encoding="utf-8", errors="replace")
    assert not re.search(r"VUID-|SYNC-HAZARD|Validation Error|\[error\]", log, re.I)
    assert "Allocator after unload: buffers=0 images=0" in log
    report = read(output / "runtime.json")
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert read(output / "frames/capture_manifest.json")["capturedFrames"] == 2
    frames, results = [], []
    target = expected()
    for i in range(2):
        frame = output / "frames" / f"frame_{i:06d}.png"
        rgb = np.asarray(Image.open(frame).convert("RGB"))
        assert rgb.shape == (256, 256, 3)
        frames.append(rgb)
        patches = np.stack([rgb[y+8:y+56, x+8:x+56] for y in range(0, 256, 64) for x in range(0, 256, 64)])
        errors = np.max(np.abs(patches - target), axis=(1, 2, 3))
        results.append(dict(frame=i, sha256=hashlib.sha256(frame.read_bytes()).hexdigest(),
                            maxErrors=dict(zip(names, errors.tolist()))))
    write(output / "samples.json", dict(fixed=fixed, player=hashlib.sha256(player.read_bytes()).hexdigest(),
                                        frames=results, pixelsPerFrame=len(names) * 48 * 48))
    assert np.array_equal(*frames), "Stationary coverage changed across frames"
    assert all(max(r["maxErrors"].values()) <= 2 for r in results), results
    print("Environment unlit", len(names), "patches on two identical frames", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--fixed", action="store_true")
    args = parser.parse_args()
    run(args.player.resolve(strict=True), args.output.resolve(), args.fixed)
