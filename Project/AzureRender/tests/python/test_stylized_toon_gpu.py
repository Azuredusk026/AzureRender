"""Single-scene native material contract with analytic patches and a mask ramp."""
from __future__ import annotations

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import base64
import copy
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess

import numpy as np
from PIL import Image

from native_render.light_lab import generate
from render_capture_layout import MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION


def read(path):
    return json.loads(path.read_bytes())


def write(path, obj):
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2), encoding="utf-8")


def build(folder, reverse=False, baked=False, chroma=False, probes=False):
    generate(folder, "directional-near")
    level = read(folder / "level.azurelevel")
    level["lights"][0].update(color=[1, 1, 1], intensity=3)
    if chroma:
        level["renderSettings"].update(vibrance=1.42, saturation=1, toneMapping=False)
        project = read(folder / "lab.azureproject")
        project["materialStencil"] = True
        write(folder / "lab.azureproject", project)
    if baked:
        level["lights"][0]["intensity"] = 0
        level["renderSettings"].update(skyIntensity=1, skyColor=[.8, .8, .8])
    if probes:
        level["lights"][0]["intensity"] = 0
        cells = np.zeros((4, 32), dtype="<f4")
        cells[:, 27] = 1
        cells[0, 3] = .5
        cells[1, 8], cells[1, 11] = .3, .2  # +X first order adds .2 at two-thirds length.
        cells[2, 19] = .25
        cells[3, [3, 11, 19]] = 1
        header = struct.pack("<8s4f3I", b"AZIV0002", -3, 3, 0, 2, 4, 1, 1)
        (folder / "probes.aziv").write_bytes(header + cells.tobytes())
        level["irradianceVolume"] = dict(version=2, asset="assets:/probes.aziv", enabled=True, intensity=1)
    if reverse:
        level["lights"][0]["shape"]["direction"] = [0, 0, 1]
        level["renderSettings"].update(toneCurve="neutral", toneMapping=True)
    write(folder / "level.azurelevel", level)
    model = read(folder / "plane.gltf")
    plane = model["meshes"][0]
    model.update(images=[], textures=[], meshes=[], materials=[], nodes=[])

    def texture(rgb):
        # A data texture synthesized from a monotonic linear ramp or a constant.
        image = Image.new("RGB", (256, 1))
        image.putdata([rgb if rgb else (i, i, i) for i in range(256)])
        png = io.BytesIO()
        image.save(png, format="PNG")
        index = len(model["images"])
        uri = "data:image/png;base64," + base64.b64encode(png.getvalue()).decode("ascii")
        model["images"].append({"uri": uri})
        model["textures"].append({"source": index})
        return index

    white, black = [1, 1, 1], [0, 0, 0]
    bands = dict(shadowColor=[.586, .609, .738], shadowBorder=.6, shadowBlur=0,
                 shadow2ndColor=[.45, .48, .6], shadow2ndBorder=.45,
                 shadow3rdColor=[.2, .24, .35], shadow3rdBorder=.2)
    ramp = texture(None)
    red, green, blue = [texture(rgb) for rgb in [(255, 0, 0), (0, 255, 0), (0, 0, 255)]]
    shade = dict(rimShadeColor=[.4, .6, .8], rimShadeBorder=.01, rimShadeFresnelPower=.1)
    cases = [
        ("lit", white, bands),
        ("first", white, dict(bands, shadowBorderMask=texture((0, 255, 255)))),
        ("second", white, dict(bands, shadowBorderMask=blue)),
        ("third", white, dict(bands, shadowBorderMask=texture((0, 0, 0)))),
        ("hard", white, dict(shadowColor=black, shadowBorderMask=ramp)),
        ("soft", white, dict(shadowColor=black, shadowBorderMask=ramp, shadowBlur=.4)),
        ("clamp", white, dict(lightMaxLimit=.8, asUnlit=.15)),
        ("unlit", white, dict(asUnlit=1, shadowStrength=0)),
        ("cap", black, dict(matcapColor=white, matcapTex=red)),
        ("rim", black, dict(rimColor=white, rimBorder=.01, rimFresnelPower=.1, rimColorTex=blue)),
        ("reflection", black, dict(reflectionColorTex=green, smoothness=0, specularToon=True, specularBorder=.1)),
        ("back", black, dict(backlightColor=white, backlightBorder=0, backlightDirectivity=1,
                             backlightMainStrength=0, backlightColorTex=red)),
        ("shade", white, dict(shade, rimShadeMask=red)),
        ("unshaded", white, dict(shade, rimShadeMask=blue)),
        ("disabled", white, dict(bands, shadowBorderMask=blue, shadowStrength=0)),
        ("scale", white, dict(bands, shadowBorderMask=blue, shadowMaskBias=[1, 0, 0])),
    ]
    if reverse:
        # Keep a neutral scale on the same draw as the backlit swatches.
        cases[:4] = [(f"gray{i}", white, dict(asUnlit=1, shadowStrength=0)) for i in range(4)]
        mask = texture((128, 128, 128))
        cases[12:14] = [(space, white, dict(shade, shadowStrength=0, asUnlit=1, rimShadeColor=black,
                                          rimShadeMask=mask, textureColorSpaces={"rimShadeMask": space}))
                        for space in ("linear", "srgb")]
    if baked:
        atlas = texture((128, 64, 0))
        cases = [(key, white, dict(shadowStrength=0))
                 for key in ("black", "indirect", "emission", "combined")]
    if chroma:
        cases = [(key, rgb, dict(shadowStrength=0, asUnlit=1))
                 for key, rgb in (("neutral", [.18]*3), ("cool", [.18, .24, .3]),
                                  ("vivid", [.9, .1, 0]), ("warm", [.3, .24, .18]))]
    if probes:
        cases = [(key, white, dict(shadowStrength=0)) for key in ("blueNode", "redNode", "direction")]
        cases.append(("albedo", [.5]*3, dict(shadowColor=white, shadowMainStrength=1, shadowMaskScale=black)))
    for i, (name, base, controls) in enumerate(cases):
        profile = {"schemaVersion": 2, "class": {"clamp": "face", "rim": "hair", "cap": "generic"}.get(name, "fabric"),
                   "stylizedToon": {"schemaVersion": 1, **controls}}
        if reverse and i < 4:
            profile["radianceScale"] = (.18, .76, 1, 4)[i]
        model["materials"].append({"name": name, "pbrMetallicRoughness": {"baseColorFactor": base + [1]},
                                   "extras": {"azureRenderMaterial": profile}})
        mesh = copy.deepcopy(plane)
        if probes:
            model["materials"][-1]["extras"]["azureProbeAnchor"] = (2, 0, 1, 3)[i]
        if baked:
            material = model["materials"][-1]
            profile["class"] = "generic"
            attributes = mesh["primitives"][0]["attributes"]
            attributes["TEXCOORD_1"] = attributes["TEXCOORD_0"]
            material["extras"]["azureLightmap"] = {
                "schemaVersion": 1, "texture": atlas, "intensity": i % 2}
            if i >= 2:
                material.update(emissiveTexture={"index": blue}, emissiveFactor=[1, 1, .25])
        mesh["primitives"][0]["material"] = i
        model["meshes"].append(mesh)
        model["nodes"].append({"mesh": i, "scale": [.25, .25, .25],
                               "translation": [2 * (i % 4) - 3, 3 - 2 * (i // 4), 0]})
    model["scenes"][0]["nodes"] = list(range(len(cases)))
    write(folder / "plane.gltf", model)
    return [name for name, _, _ in cases]


def verify(folder, names, reverse=False):
    manifest = read(folder / "frames/capture_manifest.json")
    assert manifest["capturedFrames"] == 1
    assert manifest["materialSurfaceProfileLayoutVersion"] == MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION
    report = read(folder / "runtime.json")
    assert not report["scriptErrors"] and not report["presentationErrors"]
    log = (folder / "player.log").read_text(encoding="utf-8", errors="replace")
    assert not re.search(r"VUID-|Validation Error|\[error\]", log)
    assert "Allocator after unload: buffers=0 images=0" in log
    pixels = np.asarray(Image.open(folder / "frames/frame_000000.png").convert("RGB"))
    samples = {}
    for i, name in enumerate(names):
        y, x = 64 + (i // 4) * 128, 64 + (i % 4) * 128
        samples[name] = np.median(pixels[y-3:y+3, x-3:x+3], axis=(0, 1)).tolist()
    widths = [] if "hard" not in samples else [int(np.count_nonzero((row > 12) & (row < 250))) for row in
              (pixels[192, 8:120, 0], pixels[192, 136:248, 0])]
    write(folder / "pixels.json", {"samples": samples, "edgePixels": widths})
    if "blueNode" in samples:
        for key, target in (("blueNode", [0, 0, 137]), ("redNode", [188, 0, 0]),
                            ("direction", [0, 170, 0]), ("albedo", [137]*3)):
            assert np.abs(np.subtract(samples[key], target)).max() <= 2, (key, samples[key])
        return
    if "vivid" in samples:
        # Analytic linear swatches after chroma gain about Rec.709 luminance and sRGB output.
        for key, target in (("neutral", [118]*3), ("cool", [114, 135, 153]),
                            ("vivid", [243, 89, 0]), ("warm", [152, 134, 112])):
            assert np.abs(np.subtract(samples[key], target)).max() <= 2, (key, samples[key])
        return
    if "combined" in samples:
        for key, target in (("black", [0, 0, 0]), ("indirect", [188, 137, 0]),
                            ("emission", [0, 0, 137]), ("combined", [188, 137, 137])):
            assert np.abs(np.subtract(samples[key], target)).max() <= 2, (key, samples[key])
        return
    if reverse:
        # The shoulder progressively desaturates highlights, including saturated red.
        assert samples["back"][0] > 180 and max(samples["back"][1:]) < 55, samples["back"]
        gray = np.asarray([samples[f"gray{i}"] for i in range(4)])
        assert np.ptp(gray, axis=1).max() <= 1, gray
        assert np.max(np.abs(gray[:, 0] - [118, 226, 241, 253])) <= 3, gray
        assert np.all(np.diff(gray[:, 0]) > 0), gray
        for space, target in (("linear", 187), ("srgb", 229)):
            assert np.abs(np.subtract(samples[space], target)).max() <= 3, (space, samples[space])
        return
    expected = {"lit": [255]*3, "first": [149, 155, 188], "second": [115, 122, 153],
                "third": [51, 61, 89], "clamp": [231]*3, "unlit": [255]*3,
                "cap": [255, 0, 0], "rim": [0, 0, 255], "reflection": [0, 255, 0],
                "shade": [102, 153, 204], "unshaded": [255]*3, "disabled": [255]*3, "scale": [255]*3}
    for key, target in expected.items():
        error = np.abs(np.subtract(samples[key], target)).max()
        assert math.isfinite(error) and error <= 3, (key, samples[key], target)
    assert widths[0] <= 2 and widths[1] >= 40, widths


def run(player, output, case):
    output.mkdir(parents=True, exist_ok=False)
    for name in (("front", "back-fixed") if case == "both" else (case,)):
        reverse = name == "back-fixed"
        folder = output / name
        names = build(folder, reverse, name == "baked", name == "chroma", name == "probes")
        command = [str(player), "--project", str(folder / "lab.azureproject"), "--headless", "--width", "512", "--height", "512",
                   "--capture-dir", str(folder / "frames"), "--capture-frames", "1", "--fixed-frame-step",
                   "--qa-camera", "scene", "--qa-light", "scene", "--disable-pipeline-inspection",
                   "--runtime-report", str(folder / "runtime.json")]
        if reverse:
            command.append("--disable-bindless")
        write(folder / "command.json", command)
        with (folder / "player.log").open("w", encoding="utf-8") as log:
            subprocess.run(command, check=True, cwd=folder, stdout=log, stderr=subprocess.STDOUT, timeout=103,
                           env={**os.environ, "AZURERENDER_PIPELINE_CHECKPOINTS": "1"})
        verify(folder, names, reverse)
        print(name, "passed", flush=True)
    write(output / "result.json", {"status": "passed", "case": case,
                                   "player": hashlib.sha256(player.read_bytes()).hexdigest()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--case", choices=("front", "back-fixed", "baked", "chroma", "probes", "both"), default="front")
    args = parser.parse_args()
    run(args.player.resolve(), args.output.resolve(), args.case)
