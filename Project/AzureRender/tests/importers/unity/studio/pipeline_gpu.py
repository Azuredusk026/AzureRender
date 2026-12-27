"""Exercise the combined native lighting and camera volume on the public studio."""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

from generate import generate

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "tools/importers/unity"))
from compile import compile_project


def read(path):
    return json.loads(path.read_bytes())


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")


def npr_profile():
    return {"schemaVersion": 2, "class": "generic", "styleParameters": [1, 1, 0, 0],
            "nprDiffuse": {"schemaVersion": 1, "shadowScale": .55, "shadowAlbedo": "base-color",
                           "lightingInputs": "host-scene-radiance", "shadowMask": "none", "baseAo": "one"}}


def volume(center):
    # Only this volume owns the final bloom, tone curve and LUT weight.
    return {"id": "camera-volume", "components": {"azure.post-process": {
        "type": "azure.post-process", "version": 1,
        "data": {"enabled": True, "channelMask": 0x1F800, "weight": 1, "shape": 1,
                 "center": center, "halfExtents": [.5, .5, .5], "blendDistance": 1,
                 "bloomEnabled": True, "bloomStrength": .36, "bloomThreshold": .72,
                 "bloomSoftKnee": .27, "bloomScatter": .63, "toneMode": 2, "lutContribution": .5}}}}


def configure(level, center):
    level["renderSettings"].update(
        bloomEnabled=False, bloomStrength=0, toneMapping=False, lutContribution=0,
        nprLighting={"schemaVersion": 1, "enabled": True, "useSceneIrradiance": True,
                     "ambientDirection": [0, 1, 0], "directionBias": .15,
                     "directionGain": 1.5, "directionFloor": .4, "outdoorGain": .78,
                     "shadowAmbientGain": .65, "litAmbientMix": .25, "mainColorMix": .7})
    level["nodes"].append(volume(center))


def studio(output):
    source = output / "source"
    generate(source)
    project = output / "studio"
    compile_project(source, "Assets/Probes.unity", project, strict=True)
    assets = project / "assets"
    level = read(assets / "scene.azurelevel")
    configure(level, [0, .25, 5.9])
    level["lights"].append({"id": "key", "nodeId": "node-21", "color": [1, .83, .65],
                            "intensity": 1.1, "radius": 8, "enabled": True,
                            "shape": {"type": "directional", "direction": [.36, -.48, -.8]}})
    model = read(assets / "mesh-231.gltf")
    # Keep the two outer spheres on the probe BRDF. The center uses the
    # source profile directly, so the imported generic slot cannot replace it.
    sample = model["materials"][1]["extras"]
    sample["azureRenderMaterial"] = npr_profile()
    node = next(n for n in level["nodes"] if n["id"] == "mesh-231")
    del node["materialSlots"][sample["azureSlotId"]]
    write(assets / "mesh-231.gltf", model)
    return project, level


def variant(original, case):
    level = copy.deepcopy(original)
    settings = level["renderSettings"]
    post = next(n for n in level["nodes"] if n["id"] == "camera-volume")["components"]["azure.post-process"]["data"]
    if case in ("npr", "sun", "npr-dim"):
        if case != "sun":
            settings["nprLighting"]["enabled"] = False
        if case != "npr":
            next(light for light in level["lights"] if light["id"] == "key")["intensity"] = .1
    elif case == "bloom":
        post["bloomEnabled"] = False
    elif case == "tone":
        post["toneMode"] = 1
    elif case == "lut":
        post["lutContribution"] = 0
    elif case == "sh":
        del level["irradianceVolume"]
    elif case == "centered":
        del level["reflectionProbe"]["field"]["probes"][0]["captureOffset"]
    elif case == "outside":
        post["center"][0] += 3
    elif case not in ("full", "lightmap"):
        raise ValueError(case)
    return level


def capture(player, project, folder, frames, camera):
    folder.mkdir()
    command = [player, "--project", project / "project.azureproject", "--width", "960", "--height", "540",
               "--capture-dir", folder / "frames", "--capture-frames", str(frames), "--fixed-frame-step",
               "--qa-camera", "scene", "--qa-light", "scene", "--runtime-report", folder / "runtime.json"]
    if camera:
        command += ["--qa-camera-pose", *map(str, camera)]
    write(folder / "command.json", list(map(str, command)))
    startup = None
    if sys.platform == "win32":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
    with (folder / "player.log").open("wb") as log:
        process = subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT,
                                 env=dict(os.environ, VK_LOADER_LAYERS_DISABLE="~implicit~"),
                                 startupinfo=startup, timeout=135)
    log = (folder / "player.log").read_text(encoding="utf-8", errors="replace")
    if process.returncode:
        raise RuntimeError((folder.name, process.returncode, log[-1200:]))
    diagnostics = [json.loads(line) for line in (folder / "captures/azureplayer.log.jsonl").read_bytes().splitlines()]
    errors = [row["message"] for row in diagnostics if row["level"] == "error" or
              (row["level"] == "warning" and row["subsystem"] in ("presentation", "validation"))]
    if errors or re.search(r"VUID-|SYNC-HAZARD|Validation (Error|Warning)|\[error\]", log, re.I):
        raise RuntimeError((folder.name, errors[:3], log[-500:]))
    if not any(row["message"] == "Allocator after unload: buffers=0 images=0" for row in diagnostics):
        raise RuntimeError("Missing clean allocator shutdown")
    messages = [row["message"] for row in diagnostics]
    modes = [line for line in messages if line.startswith("Validation layer:")]
    if modes not in (["Validation layer: enabled"], ["Validation layer: disabled"]):
        raise RuntimeError(f"Missing or inconsistent validation diagnostics: {modes}")
    resources = [line for line in messages if line.startswith(("Reflection field:", "Irradiance volume:"))]
    runtime = read(folder / "runtime.json")
    if runtime["presentationErrors"] or runtime["scriptErrors"]:
        raise RuntimeError((folder.name, runtime["presentationErrors"][:2], runtime["scriptErrors"][:2]))
    files = sorted((folder / "frames").glob("*.png"))
    if len(files) != frames:
        raise RuntimeError("Incomplete capture")
    pixels = [np.asarray(Image.open(f).convert("RGB"), dtype=np.int16) for f in files]
    if pixels[-1].shape != (540, 960, 3) or pixels[-1].std() < 5:
        raise RuntimeError("Blank or incorrectly sized capture")
    manifest = read(folder / "frames/capture_manifest.json")
    result = {"gpu": manifest["gpu"], "grade": manifest["gradeSettings"], "bloom": manifest["bloomSettings"],
              "npr": manifest["nprLighting"], "irradiance": manifest["irradianceResourceKind"],
              "frames": frames, "resources": resources, "validation": "Validation layer: enabled" in messages,
              "maxDrift": max(int(np.abs(image - pixels[-1]).max()) for image in pixels),
              "sha256": hashlib.sha256(files[-1].read_bytes()).hexdigest()}
    write(folder / "result.json", result)
    return pixels[-1], result


def compare(reference, image):
    delta = np.abs(reference - image)
    return {"pixels": int(np.count_nonzero(delta.max(axis=2) >= 2)),
            "peak": int(delta.max()), "mean": round(float(delta.mean()), 6)}


CASES = ("npr", "sun", "npr-dim", "bloom", "tone", "lut", "sh", "centered", "outside", "lightmap")


def run(player, output, cases, validation=None):
    project, original = studio(output)
    field = original["reflectionProbe"]
    if (field["version"] != 4 or len(field["field"]["probes"]) != 2 or
            field["field"]["probes"][0]["captureOffset"] != [0, -2.25, 0]):
        raise RuntimeError("Missing off-center reflection capture")
    shell = project / "assets/mesh-211.gltf"
    baked = shell.read_bytes()
    scene = project / "assets/scene.azurelevel"
    report, receivers = {}, {}
    for case in ("full", *cases):
        print(case, flush=True)
        if case == "lightmap":
            model = read(shell)
            for material in model["materials"]:
                del material["extras"]["azureLightmap"]
            write(shell, model)
        write(scene, variant(original, case))
        try:
            image, result = capture(player, project, output / case, 6 if case == "full" else 2,
                                    [0, .25, 5.9, 0, .25, 0, 39])
        finally:
            if case == "lightmap":
                shell.write_bytes(baked)
            write(scene, original)
        if case in ("full", "npr", "sun", "npr-dim"):
            # Stay inside the center sphere, away from its silhouette and the stand.
            receivers[case] = image[205:298, 442:518].copy()
        if case == "full":
            reference = image
        else:
            result["delta"] = compare(reference, image)
            if case in receivers:
                result["center"] = compare(receivers["full"], receivers[case])
        report[case] = result
        write(output / "pipeline.json", report)
        print(case, result.get("delta"), "drift", result["maxDrift"], flush=True)
    if len(receivers) == 4:
        # A constant NPR tint would pass both isolated toggles. Measure the
        # light response with the same material in both shading modes.
        response = compare(receivers["full"] - receivers["sun"], receivers["npr"] - receivers["npr-dim"])
        report["npr-dim"]["lightResponseDifference"] = response
        write(output / "pipeline.json", report)
        print("NPR light response", response, flush=True)
        if response["pixels"] < 64:
            raise RuntimeError("NPR did not change the key-light response")
    for name, row in report.items():
        grade = row["grade"]
        if validation and row["validation"] != (validation == "enabled"):
            raise RuntimeError(f"Unexpected validation mode in {name}")
        expected = ["Reflection field: 2 local probes"]
        if name != "sh":
            expected.append("Irradiance volume: 8 samples")
        if sorted(row["resources"]) != sorted(expected):
            raise RuntimeError(f"Probe resource mismatch in {name}: {row['resources']}")
        if not (row["gpu"] == report["full"]["gpu"] and row["npr"]["useSceneIrradiance"] and
                row["npr"]["enabled"] == (name not in ("npr", "npr-dim")) and
                row["irradiance"] == ("none" if name == "sh" else "grid") and
                row["bloom"]["enabled"] == (name not in ("bloom", "outside")) and
                row["bloom"]["strength"] == (0 if name == "outside" else .36) and
                grade["toneMappingEnabled"] == (name != "outside") and
                grade["toneCurve"] == ("neutral" if name == "tone" else "aces") and
                grade["lutContribution"] == (0 if name in ("lut", "outside") else .5) and
                grade["lut"]["dimension"] > 1):
            raise RuntimeError(f"Unexpected lighting or volume state for {name}")
        if row["maxDrift"] > 1:
            raise RuntimeError(f"Static scene flickered in {name}")
        if name != "full" and row["delta"]["pixels"] < 64:
            raise RuntimeError(f"No measurable pixel response to {name}")
        if "center" in row and row["center"]["pixels"] < 64:
            raise RuntimeError(f"No NPR receiver response to {name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--case", choices=CASES, action="append")
    parser.add_argument("--expected-validation", choices=("enabled", "disabled"))
    args = parser.parse_args()
    if args.output:
        args.output.mkdir(parents=True, exist_ok=False)
        run(args.player.resolve(), args.output.resolve(), args.case or CASES, args.expected_validation)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            run(args.player.resolve(), Path(tmp), args.case or CASES, args.expected_validation)
