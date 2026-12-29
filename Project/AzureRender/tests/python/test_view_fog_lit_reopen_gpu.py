"""Check generated view fog and authored local lighting on cold Player starts."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess

import numpy as np
from PIL import Image

from native_render.light_lab import generate
from test_unlit_texture_layers_gpu import linear


SIZE = 128
BUDGET = .008
DEPTH = 5
START = 1.
DENSITY = .19
SCATTERING_COLOR = np.array([.07, .14, .22])
WINDOW = np.s_[51:77, 51:77]
FILES = ("lab.azureproject", "level.azurelevel", "plane.gltf")


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def fixture(root, samples, mode):
    generate(root, "spot")
    level = read(root / "level.azurelevel")
    level["renderSettings"]["antiAliasing"] = 4 if samples == 4 else 0
    if samples == 4:
        level["renderSettings"]["schemaVersion"] = 19
    level["lights"][0].update(color=[.9, .6, .3], intensity=1.25)
    if mode != "clear":
        level["viewFog"] = {
            "schemaVersion": 3 if mode == "generated" else 2,
            "enabled": True,
            "asset": "",
            "captureView": None,
            "projection": dict(schemaVersion=1, extent=[SIZE, SIZE], pixelOrigin="upper-left", framePhase=0,
                               pixelCenterOffset=.5, jitterRadius=0, depthEncoding=[0, 1, 1],
                               minimumViewDepth=0, nearFadeWidth=1e-6),
            "analytic": {"schemaVersion": 1, "aerial": None, "height": {
                "schemaVersion": 1, "startViewDepth": START, "minimumTransmittance": 0,
                "transmittanceBias": [0, 0, 0, 0], "layers": [
                    {"density": DENSITY, "heightFalloff": 0, "referenceHeight": 0,
                     "scatteringColor": SCATTERING_COLOR.tolist()}]}},
        }
        if mode == "generated":
            level["viewFog"]["generatedHeightVolume"] = {"dimensions": [16, 16, 48], "farViewDepth": 16}
    write(root / "level.azurelevel", level)


def record(player, resources, root, run):
    run.mkdir()
    frames = run / "frames"
    command = [str(player), "--resource-root", str(resources), "--project", str(root / "lab.azureproject"),
               "--width", str(SIZE), "--height", str(SIZE), "--capture-dir", str(frames),
               "--capture-frames", "4", "--fixed-frame-step", "--qa-camera", "scene", "--qa-light", "scene"]
    write(run / "command.json", command)
    env = dict(os.environ, VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LOADER_DEBUG="layer")
    with (run / "player.log").open("w", encoding="utf-8") as log:
        subprocess.run(command, cwd=run, env=env, stdout=log, stderr=subprocess.STDOUT,
                       timeout=100, check=True)


def read_capture(run, samples, match):
    frames = run / "frames"
    log = (run / "player.log").read_text(errors="replace")
    assert 'Insert instance layer "VK_LAYER_KHRONOS_validation"' in log, run
    assert not re.search(r"VUID-|SYNC-HAZARD|Validation (?:Error|Warning)|\[error\]", log, re.I), run
    diagnostics = [json.loads(line) for line in (run / "captures/azureplayer.log.jsonl").read_text().splitlines()]
    assert any(row["message"] == "Allocator after unload: buffers=0 images=0" for row in diagnostics), run
    assert not any(row["level"] == "error" for row in diagnostics), run
    manifest = read(frames / "capture_manifest.json")
    assert manifest["rasterizationSamples"] == samples, (run, manifest["rasterizationSamples"])
    if match != "disabled":
        assert manifest["snapshotRasterizationSamples"] == samples, run
    assert manifest["viewFogMatch"] == match, (run, manifest["viewFogMatch"])
    paths = sorted(frames.glob("frame_*.png"))
    assert len(paths) == 4, run
    images = []
    for path in paths:
        with Image.open(path) as image:
            images.append(np.array(image.convert("RGB")))
    assert all(np.array_equal(image, images[0]) for image in images), run
    return images[0], digest(paths[0])


def run(player, resources, output, reuse_single=None):
    output.mkdir()
    transmittance = math.exp(-DENSITY * (DEPTH - START))
    report = {"playerSHA256": digest(player),
              "shaderSHA256": {path.name: digest(path) for path in sorted((resources / "shaders").glob("view_fog*.spv"))},
              "budget": BUDGET, "transmittance": transmittance, "cases": {}}
    by_samples = {}
    for samples in (1, 4):
        rendered = {}
        reuse = reuse_single if samples == 1 else None
        if reuse:
            archived = read(reuse / "report.json")
            assert archived["playerSHA256"] == report["playerSHA256"]
            assert archived["shaderSHA256"] == report["shaderSHA256"]
        for mode, match in (("clear", "disabled"), ("analytic", "analytic-only"), ("generated", "generated-height")):
            tag = f"{samples}x-{mode}"
            project = output / ("input-" + tag)
            fixture(project, samples, mode)
            fingerprints = {name: digest(project / name) for name in FILES}
            run_root = reuse or output
            if reuse:
                assert archived["cases"][tag]["inputs"] == fingerprints, tag
            else:
                record(player, resources, project, run_root / tag)
            image, frame = read_capture(run_root / tag, samples, match)
            if reuse:
                assert archived["cases"][tag]["frameSHA256"] == frame, tag
            if mode == "generated":
                reopen_root = run_root / (tag + "-reopen")
                if not reuse:
                    record(player, resources, project, reopen_root)
                reopened, reopened_hash = read_capture(reopen_root, samples, match)
                assert frame == reopened_hash and np.array_equal(image, reopened), tag
            rendered[mode] = image
            assert fingerprints == {name: digest(project / name) for name in FILES}, tag
            report["cases"][tag] = {"match": match, "inputs": fingerprints, "frameSHA256": frame,
                                    "stableFrames": 8 if mode == "generated" else 4,
                                    "coldStarts": 2 if mode == "generated" else 1,
                                    "liveBuffers": 0, "liveImages": 0}
            write(output / "report.json", report)
            print(tag, match, flush=True)
        base = linear(rendered["clear"][WINDOW])
        assert float(base[..., 0].mean() - base[..., 2].mean()) > .02, "Authored colored spot must be observable"
        expect = base * transmittance + SCATTERING_COLOR * (1 - transmittance)
        for mode in ("analytic", "generated"):
            report["cases"][f"{samples}x-{mode}"]["maximumLinearError"] = float(
                np.max(np.abs(linear(rendered[mode][WINDOW]) - expect)))
        report["cases"][f"{samples}x-generated"]["analyticMaximumDelta"] = float(
            np.max(np.abs(linear(rendered["generated"][WINDOW]) - linear(rendered["analytic"][WINDOW]))))
        by_samples[samples] = rendered
        write(output / "report.json", report)
    report["singleVsFourInteriorMaximumDelta"] = {mode: float(np.max(
        np.abs(linear(by_samples[1][mode][WINDOW]) - linear(by_samples[4][mode][WINDOW]))))
        for mode in by_samples[1]}
    write(output / "report.json", report)
    assert all(record.get("maximumLinearError", 0) <= BUDGET and
               record.get("analyticMaximumDelta", 0) <= BUDGET for record in report["cases"].values()), report
    assert max(report["singleVsFourInteriorMaximumDelta"].values()) <= BUDGET, report
    print("Fog and authored spot lighting passed cold restart and sample comparison", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--reuse-single-sample", type=Path)
    args = parser.parse_args()
    run(args.executable.resolve(), args.resources.resolve(), args.output.resolve(), args.reuse_single_sample)
