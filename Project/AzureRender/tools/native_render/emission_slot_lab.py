"""Check a textured HDR material override and preserve every Player capture attempt."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import mkdtemp

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from convert_material_semantics import emission_profile
from native_render.light_lab import generate

TEXTURE_ID = "15e3ed26-b16f-45e2-86ba-b2c63d362a60"
MATERIAL_ID = "83881383-107b-46e3-a638-0cffaa9c00c0"


def write(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fixture(folder, light, enabled):
    generate(folder, light)
    model_path = folder / "plane.gltf"
    model = read(model_path)
    material = model["materials"][0]
    material["name"] = "panel"
    material["pbrMetallicRoughness"]["baseColorFactor"] = [.16, .08, .05, 1]
    write(model_path, model)
    level_path = folder / "level.azurelevel"
    level = read(level_path)
    transform = {"type": "azure.transform", "version": 1, "data": {"scale": [.33, .33, 1]}}
    panel = level["nodes"][0]
    panel["components"] = {"azure.transform": transform}
    transform["data"]["translation"] = [-1.6, 0, 0]
    level["nodes"].append({
        "id": "adjacent", "resourceId": "plane",
        "components": {"azure.transform": {**transform, "data": {**transform["data"], "translation": [1.6, 0, 0]}}},
    })
    texture = Image.new("RGB", (8, 8))
    texture.paste((32, 192, 240), (0, 0, 4, 8))
    texture.paste((45, 228, 196), (4, 0, 8, 8))
    texture.save(folder / "emission.png")
    write(folder / "emission.png.azmeta",
          dict(schemaVersion=1, id=TEXTURE_ID, dependencies=[], settings={}))
    write(folder / "emission.azurematerial",
          emission_profile(material, model, {}, TEXTURE_ID, [.2, 1.4, 1.65]))
    write(folder / "emission.azurematerial.azmeta",
          dict(schemaVersion=1, id=MATERIAL_ID, dependencies=[TEXTURE_ID], settings={}))
    if enabled:
        panel["materialSlots"] = {"name:panel": MATERIAL_ID}
    write(level_path, level)
    return folder / "lab.azureproject"


def capture(player, resources, case, light, enabled, frames):
    case.mkdir(parents=True, exist_ok=True)
    # Logs, runtime report, profile and frames share one attempt identity.
    attempt = Path(mkdtemp(prefix="attempt-", dir=case))
    project = fixture(attempt / "project", light, enabled)
    frames_dir = attempt / "frames"
    report = attempt / "runtime.json"
    command = [str(player), "--resource-root", str(resources), "--project", str(project),
               "--save-root", str(attempt / "profile"), "--capture-dir", str(frames_dir),
               "--runtime-report", str(report), "--width", "256", "--height", "256",
               "--capture-frames", str(frames), "--fixed-frame-step", "--qa-camera", "scene", "--qa-light", "scene"]
    env = os.environ.copy()
    env["PATH"] = str(player.parent) + os.pathsep + env["PATH"]
    env["AZURERENDER_EDITOR_CONFIG"] = str(attempt / "editor")
    env["VK_INSTANCE_LAYERS"] = "VK_LAYER_KHRONOS_validation"
    env["VK_LOADER_DEBUG"] = "layer"
    log_path = attempt / "player.log"
    with log_path.open("x", encoding="utf-8") as log:
        result = subprocess.run(command, cwd=attempt, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=120)
    if result.returncode:
        raise RuntimeError(f"Player exited with code {result.returncode}. See {log_path}")
    log = log_path.read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log, log_path
    assert 'Insert instance layer "VK_LAYER_KHRONOS_validation"' in log, log_path
    assert not any(text in log for text in ("VUID-", "SYNC-HAZARD", "Validation Error")), log_path
    runtime = read(report)
    assert not runtime["presentationErrors"] and not runtime["scriptErrors"], report
    assert read(frames_dir / "capture_manifest.json")["capturedFrames"] == frames, frames_dir
    image = frames_dir / f"frame_{frames-1:06d}.png"
    with Image.open(image) as loaded:
        pixels = np.asarray(loaded.convert("RGB"), dtype=np.int16)
    return pixels, {"frame": digest(image), "attempt": attempt.name, "frames": frames}


def run(player, resources, output):
    report = {"player": digest(player), "cases": {}}
    for light, frames in (("dark", 1), ("point", 1), ("directional-near", 4)):
        pictures, receipts = {}, {}
        for name in ("baseline", "emission", "rollback"):
            print(f"Capture {light}/{name}", flush=True)
            pictures[name], receipts[name] = capture(player, resources, output / light / name,
                                                     light, name == "emission", frames)
        assert receipts["baseline"]["frame"] == receipts["rollback"]["frame"], light
        delta = np.max(np.abs(pictures["emission"] - pictures["baseline"]), axis=2)
        left = np.s_[100:156, 50:104]
        right = np.s_[100:156, 154:208]
        assert np.all(delta[left] > 4) and not np.any(delta[right]), light
        assert not np.any(delta[:, 128:]), light
        report["cases"][light] = {"captures": receipts, "changedAbove4": int((delta > 4).sum()),
                                  "adjacentChanged": int(np.count_nonzero(delta[right])),
                                  "before": pictures["baseline"][128, 76].tolist(),
                                  "after": pictures["emission"][128, 76].tolist()}
    with (output / f"receipt-{receipts['rollback']['attempt']}.json").open("x", encoding="utf-8") as summary:
        json.dump(report, summary, indent=2)
        summary.write("\n")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("player", "resources", "output"):
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(run(args.player.resolve(), args.resources.resolve(), args.output.resolve()), indent=2))
