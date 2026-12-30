"""Single fixed-frame contract for optional material lobes and shadow ordering."""
from __future__ import annotations

import argparse
import base64
import hashlib
import io
import os
from pathlib import Path
import re
import struct
import subprocess

import numpy as np
from PIL import Image

import engine_paths  # Shared project paths for direct runs.
from test_stylized_toon_gpu import build, read, write, MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION


def patches(folder: Path):
    names = build(folder)
    scene = read(folder / "plane.gltf")
    red = scene["materials"][names.index("cap")]["extras"]["azureRenderMaterial"]["stylizedToon"]["matcapTex"]
    white, black = [1] * 3, [0] * 3
    cap = dict(matcapEnabled=True, matcapBlendMode="multiply", shadowStrength=0)
    lit = dict(cap, matcapEnableLighting=1, lightMaxLimit=.5)
    spec = dict(reflectionColor=[0, 1, 0, 1], smoothness=.5, specularToon=True, specularBorder=.1)
    mask = dict(shadowColor=black, shadowBorder=.75, shadowBlur=.4, shadowMaskScale=[.4, 1, 1])
    side = dict(shadowColor=black, shadowBorder=.5, shadowBlur=0)
    # Values on the right are linear. Without a tone curve these convert
    # directly to the sRGB values in the final attachment.
    cases = [
        ("absent", black, {}, black),
        ("white", black, dict(matcapEnabled=True), white),
        ("disabled", black, dict(matcapEnabled=False, matcapTex=red), black),
        ("texture", black, dict(matcapTex=red), [1, 0, 0]),
        ("multiply", [.25]*3, cap, [.25]*3),
        ("lighting", [.25]*3, lit, [.0625]*3),
        ("tint", [.25]*3, dict(cap, matcapMainStrength=1), [.0625]*3),
        ("both", [.25]*3, dict(lit, matcapMainStrength=1), [.015625]*3),
        ("direct", black, dict(spec, applyReflection=False), [0, 1, 0]),
        ("disabledSpec", black, dict(spec, applySpecular=False, applyReflection=False), black),
        ("pre", white, mask, black),
        ("post", white, dict(mask, shadowPostAO=True), [.45]*3),
        ("front", white, dict(side, backfaceForceShadow=1), white),
        ("reverse", white, side, white),
        ("forced", white, dict(side, backfaceForceShadow=1), black),
        ("half", white, dict(side, backfaceForceShadow=.5), [63/127]*3),
    ]
    assert len(scene["materials"]) == len(cases)
    for i, (name, base, controls, _) in enumerate(cases):
        material = scene["materials"][i]
        material["name"] = name
        material["pbrMetallicRoughness"]["baseColorFactor"] = base + [1]
        material["extras"]["azureRenderMaterial"] = {
            "schemaVersion": 2, "class": "generic", "stylizedToon": {"schemaVersion": 1, **controls}}
        if i == 8:
            # Tilt the highlight away from its centre. The roughness lobe
            # stays in-band at this angle, a narrow Phong spike does not.
            scene["nodes"][i]["rotation"] = [.195090322, 0, 0, .9807852804]
        if i >= 12:
            material["doubleSided"] = True
        if i >= 13:
            scene["nodes"][i]["rotation"] = [0, 1, 0, 0]
    write(folder / "plane.gltf", scene)
    return {name: rgb for name, _, _, rgb in cases}


def coverage_patches(folder: Path):
    names = build(folder)
    scene = read(folder / "plane.gltf")
    ramp = scene["materials"][names.index("hard")]["extras"]["azureRenderMaterial"]["stylizedToon"]["shadowBorderMask"]
    # One texel per pixel. The middle four texels cover two full derivative quads.
    image = Image.new("RGB", (128, 1))
    image.putdata([(min(255, max(0, 32 + (x - 62) * 64)),) * 3 for x in range(128)])
    png = io.BytesIO()
    image.save(png, format="PNG")
    scene["images"][scene["textures"][ramp]["source"]]["uri"] = (
        "data:image/png;base64," + base64.b64encode(png.getvalue()).decode("ascii"))
    scene["textures"][ramp]["sampler"] = 0
    scene["samplers"] = [dict(minFilter=9728, magFilter=9728)]
    targets = {}
    for i, mat in enumerate(scene["materials"]):
        aa = (None, 0, .5, 1)[i // 4]
        border, blur = ((128, 0), (128, 96), (32, 128), (224, 128))[i % 4]
        style = dict(schemaVersion=1, shadowColor=[0, 0, 0], shadowBorder=border/255,
                     shadowBlur=blur/255, shadowBorderMask=ramp)
        if aa is None:
            width = max(64, blur)
            lo = border - width/2
        else:
            style["aaStrength"] = aa
            lo = max(0, border - blur/2)
            width = min(255, min(255, border + blur/2) - lo + aa*64)
        def sample(value):
            if not width:
                return int(value >= lo)
            return max(0, min(1, (value - lo) / width))
        mat["name"] = f"coverage-{i}"
        mat["pbrMetallicRoughness"]["baseColorFactor"] = [1] * 4
        mat["extras"] = {"azureRenderMaterial": {"schemaVersion": 2, "class": "generic", "stylizedToon": style}}
        targets[mat["name"]] = [[sample(v)]*3 for v in (32, 96, 160, 224)]
    write(folder / "plane.gltf", scene)
    return targets


def edge_patches(folder: Path):
    # Columns span the two independent masks. Reverse winding in the lower
    # half and alternate local reception to exercise all eight flag words.
    build(folder)
    scene, level = read(folder / "plane.gltf"), read(folder / "level.azurelevel")
    level["lights"][0]["shape"]["direction"] = [-.8, 0, .6]
    targets = {}
    for i, mat in enumerate(scene["materials"]):
        reverse, receive, rim, back = (bool(i & bit) for bit in (8, 4, 2, 1))
        if reverse:
            scene["nodes"][i]["rotation"] = [0, 1, 0, 0]
        # Isolate red transmission from the black albedo. Direct and
        # indirect rim use green and blue respectively.
        style = dict(schemaVersion=1, shadowStrength=0, asUnlit=1, receiveLocalShadows=receive,
                     backlightColor=[1, 0, 0], backlightDirectivity=.001, backlightBorder=.01,
                     backlightReceiveShadow=0, backlightViewStrength=0, backlightMainStrength=0,
                     backlightBackfaceMask=back,
                     rimColor=[0, 1, 0], rimIndirColor=[0, 0, 1], rimFresnelPower=.01,
                     rimDirStrength=1, rimBorder=.01, rimIndirBorder=.01, rimBackfaceMask=rim)
        mat["name"] = f"edge-{i}"
        mat["doubleSided"] = True
        mat["pbrMetallicRoughness"]["baseColorFactor"] = [0, 0, 0, 1]
        mat["extras"] = {"azureRenderMaterial": {
            "schemaVersion": 2, "class": "generic", "stylizedToon": style}}
        targets[mat["name"]] = [int(not (reverse and back))] + [int(not (reverse and rim))]*2
    write(folder / "plane.gltf", scene)
    write(folder / "level.azurelevel", level)
    return targets


def light_patches(folder: Path):
    # With a red key, incident blue/green from behind and a signed SH
    # gradient, clamping early or applying N.L twice gives distinct colours.
    build(folder)
    scene, level = read(folder / "plane.gltf"), read(folder / "level.azurelevel")
    level["lights"][0].update(color=[1, 0, 0], intensity=.8)
    level["nodes"].append(dict(id="fill"))
    level["lights"].append(dict(id="fill", nodeId="fill", color=[0, 1, .5], intensity=.18,
                                radius=10, shape=dict(type="directional", direction=[-.8, 0, .6])))
    gradients = np.array([[0, 0, 0], [0, -.2, 0], [0, 0, .18], [-.17, 0, -.1]])
    cells = np.zeros((4, 32), dtype="<f4")
    cells[:, 8:11] = gradients
    cells[:, 11] = .06
    cells[:, 27] = 1
    header = struct.pack("<8s4f3I", b"AZIV0002", -3, 3, 0, 2, 4, 1, 1)
    (folder / "probes.aziv").write_bytes(header + cells.tobytes())
    level["irradianceVolume"] = dict(version=2, asset="assets:/probes.aziv", enabled=True, intensity=1)
    write(folder / "level.azurelevel", level)
    targets = {}
    for i, material in enumerate(scene["materials"]):
        row, col = divmod(i, 4)
        gradient = gradients[col]
        main = np.array([0, 0, .8 * .0396819152])
        signed = main + gradient / 3
        sh = .06 + (2 / 3) * np.dot(signed, gradient) / np.linalg.norm(signed)
        upper = gradient.copy()
        upper[1] = abs(upper[1])
        combined = main + upper / 3 + np.array([.072, 0, -.054])
        normal = np.array([0, 0, 1.])
        if col == 1:
            # Tilt toward +Y to distinguish signed SH lookup from band lighting.
            scene["nodes"][i]["rotation"] = [-.382683432, 0, 0, .923879533]
            normal = np.array([0, 1, 1]) / np.sqrt(2)
        cosine = np.dot(normal, combined) / np.linalg.norm(combined)
        target = np.array([.8, .18 + max(0, sh), .09])
        name = ("radiance", "clamp", "above", "below")[row] + str(col)
        controls = dict(schemaVersion=1, shadowStrength=0)
        if row == 1:
            controls.update(lightMinLimit=.25, lightMaxLimit=.7, asUnlit=.2)
            target = np.minimum(.7, np.clip(target, .25, .7) * .8 + .2)
        if row >= 2:
            threshold = .5 + .5 * cosine + (-.015 if row == 2 else .015)
            assert 0 < threshold < 1
            controls.update(shadowStrength=1, shadowColor=[0]*3, shadowBorder=float(threshold))
            if row == 3:
                target *= 0
        material["name"] = name
        material["pbrMetallicRoughness"]["baseColorFactor"] = [1]*4
        material["extras"] = {"azureProbeAnchor": col, "azureRenderMaterial": {
            "schemaVersion": 2, "class": "fabric", "stylizedToon": controls}}
        targets[name] = target.tolist()
    write(folder / "plane.gltf", scene)
    return targets


def local_shadow_patches(folder: Path):
    # A red directional light reaches every receiver. The green point lights
    # a board with four materials per row, two of which opt out of occlusion.
    build(folder)
    scene, level = read(folder / "plane.gltf"), read(folder / "level.azurelevel")
    level["lights"][0].update(color=[1, 0, 0], intensity=.18)
    components = {
        "azure.transform": {"translation": [0, 0, 4]},
        "azure.object-shadow": {"enabled": True, "localNear": .1, "filterRadiusX": 0, "filterRadiusY": 0},
    }
    level["nodes"].append(dict(id="point", components={
        k: dict(type=k, version=1, data=v) for k, v in components.items()}))
    level["lights"].append(dict(id="point", nodeId="point", color=[0, 1, 0], intensity=.8, radius=10,
                                shape=dict(type="point", falloff="range-power", falloffExponent=1)))
    targets = {}
    for i, mat in enumerate(scene["materials"]):
        x, y, _ = scene["nodes"][i]["translation"]
        receiver = dict(schemaVersion=1, shadowStrength=0)
        if i % 4 != 0:
            receiver["receiveLocalShadows"] = i % 2 == 0
        mat["name"] = f"patch-{i}"
        mat["doubleSided"] = True
        mat["pbrMetallicRoughness"]["baseColorFactor"] = [1, 1, 1, 1]
        mat["extras"] = {"azureRenderMaterial": {
            "schemaVersion": 2, "class": "generic", "stylizedToon": receiver}}
        if y > 0:
            # Occlude the tile centre along its light ray. The blocker's
            # camera projection stays at least .25 m away from that probe.
            scene["nodes"].append(dict(mesh=i, scale=[.0625]*3, translation=[x / 2, y / 2, 2]))
        visible = y < 0 or i % 2 != 0
        green = .8 * (1. - (x*x + y*y + 16.) / 100.) if visible else 0.
        targets[mat["name"]] = [.18, green, 0]
    scene["scenes"][0]["nodes"] = list(range(len(scene["nodes"])))
    write(folder / "plane.gltf", scene)
    write(folder / "level.azurelevel", level)
    return targets


def check(folder: Path, targets):
    report = read(folder / "runtime.json")
    log = (folder / "player.log").read_text(encoding="utf-8", errors="replace")
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert not re.search(r"VUID-|Validation Error|\[error\]", log)
    assert "Allocator after unload: buffers=0 images=0" in log
    manifest = read(folder / "frames/capture_manifest.json")
    assert manifest["capturedFrames"] == 1
    assert manifest["materialSurfaceProfileLayoutVersion"] == MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION
    pixels = np.asarray(Image.open(folder / "frames/frame_000000.png").convert("RGB"))
    results, failures = {}, {}
    for i, (name, target) in enumerate(targets.items()):
        y, x = 64 + (i // 4) * 128, 64 + (i % 4) * 128
        linear = np.asarray(target)
        width = 2 if linear.ndim == 2 else 3
        values = pixels[y-3:y+3, x-width:x+width]
        expected = np.rint(255 * np.where(linear < .0031308, linear*12.92, 1.055*linear**(1/2.4)-.055)).astype(int)
        error = int(np.max(np.abs(values.astype(np.int32) - expected)))
        sample = np.median(values, axis=0 if linear.ndim == 2 else (0, 1))
        results[name] = dict(expected=expected.tolist(), sample=sample.tolist(), error=error)
        if error > 3:
            failures[name] = results[name]
    write(folder / "pixels.json", results)
    assert not failures, failures


def run(player: Path, output: Path, fixed: bool, lights: bool, local_shadows: bool = False,
        edges: bool = False, coverage: bool = False):
    make_board = local_shadow_patches if local_shadows else light_patches if lights else patches
    if edges:
        make_board = edge_patches
    if coverage:
        make_board = coverage_patches
    targets = make_board(output)
    command = [str(player), "--project", str(output / "lab.azureproject"), "--headless", "--width", "512",
               "--height", "512", "--capture-dir", str(output / "frames"), "--capture-frames", "1",
               "--fixed-frame-step", "--qa-camera", "scene", "--qa-light", "scene",
               "--disable-pipeline-inspection", "--runtime-report", str(output / "runtime.json")]
    if fixed:
        command.append("--disable-bindless")
    if local_shadows:
        command += ["--gpu-timing", "--gpu-timing-output", str(output / "gpu.json")]
    write(output / "command.json", command)
    with (output / "player.log").open("w", encoding="utf-8") as log:
        subprocess.run(command, check=True, cwd=output, stdout=log, stderr=subprocess.STDOUT, timeout=98,
                       env={**os.environ, "AZURERENDER_PIPELINE_CHECKPOINTS": "1"})
    check(output, targets)
    if local_shadows:
        pages = read(output / "gpu.json")["shadowSubmissions"]
        assert not pages["overflowFrames"] and len(pages["runs"]) == 1
        lights_in_view = pages["runs"][0]["lights"]
        assert len(lights_in_view) == 1 and lights_in_view[0]["views"] == 6
    write(output / "result.json", dict(status="passed", patches=len(targets), fixed=fixed, lights=lights,
                                       localShadows=local_shadows, edges=edges, coverage=coverage,
                                       player=hashlib.sha256(player.read_bytes()).hexdigest()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--fixed", action="store_true")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--lights", action="store_true")
    group.add_argument("--local-shadows", action="store_true")
    group.add_argument("--edges", action="store_true")
    group.add_argument("--coverage", action="store_true")
    args = parser.parse_args()
    run(args.player.resolve(), args.output.resolve(), args.fixed, args.lights, args.local_shadows, args.edges, args.coverage)
