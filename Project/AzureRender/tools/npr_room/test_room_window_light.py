"""Check local-light fixtures through the production Player and editor."""

import argparse
from copy import deepcopy
import hashlib
from itertools import groupby
import json
from math import isclose
import os
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess

from PIL import Image


ENGINE = Path(__file__).resolve().parents[2]
EXAMPLE = ENGINE / "examples" / "window-light"
SIZE = (320, 160)
FRAMES = 10
# Both rectangles are on the back wall and within the spot cone.
INSIDE_BOX = (172, 48, 185, 62)
OUTSIDE_BOX = (236, 48, 249, 62)
# Both wall points lie in the cone. The 45-degree box admits only the first.
ALCOVE_POINTS = ((0.95, 0.95), (0.95, 0.0))
ALCOVE_ID = "windowless-alcove"
ALCOVE_FILE = "alcove.azurelevel"


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def capture(player, root, level, name):
    folder = root / name
    folder.mkdir()
    project = root / "project" / "project.azureproject"
    write_json(project.with_name("exhibit.azurelevel"), level)
    frames = folder / "frames"
    command = [
        str(player), "--project", str(project),
        "--width", str(SIZE[0]), "--height", str(SIZE[1]),
        "--qa-camera", "scene", "--qa-light", "scene", "--fixed-frame-step",
        "--capture-dir", str(frames), "--capture-frames", str(FRAMES),
        "--capture-fps", "30", "--runtime-report", str(folder / "runtime.json"),
    ]
    write_json(folder / "command.json", command)
    with (folder / "player.log").open("w", encoding="utf-8") as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, cwd=root, timeout=70, check=True)
    log = (folder / "player.log").read_text(encoding="utf-8", errors="replace")
    if re.search(r"VUID-|Validation Error|\[error\]", log):
        raise AssertionError(f"{name}: Player reported a validation error")
    if "Allocator after unload: buffers=0 images=0" not in log:
        raise AssertionError(f"{name}: Player did not confirm clean resource release")
    runtime = json.loads((folder / "runtime.json").read_text(encoding="utf-8"))
    if runtime["scriptErrors"] or runtime["presentationErrors"]:
        raise AssertionError(f"{name}: Player reported runtime errors")
    paths = sorted(frames.glob("frame_*.png"))
    if len(paths) != FRAMES:
        raise AssertionError(f"{name}: expected {FRAMES} frames, received {len(paths)}")
    return paths


def measure(off_path, on_path):
    with Image.open(off_path) as off_image, Image.open(on_path) as on_image:
        if off_image.size != SIZE or on_image.size != SIZE:
            raise AssertionError(f"Expected {SIZE} captures, received {off_image.size} and {on_image.size}")
        off = off_image.convert("L")
        on = on_image.convert("L")
        near = [new - old for old, new in zip(off.crop(INSIDE_BOX).tobytes(), on.crop(INSIDE_BOX).tobytes())]
        far = [abs(new - old) for old, new in zip(off.crop(OUTSIDE_BOX).tobytes(), on.crop(OUTSIDE_BOX).tobytes())]
    return {"insideMedianIncrease": median(near), "outsideMaxDifference": max(far)}


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def run_host(folder, command, environment):
    write_json(folder / "command.json", [str(value) for value in command])
    startup = None
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
    with (folder / "host.log").open("w", encoding="utf-8") as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, cwd=folder,
                       env=environment, startupinfo=startup, timeout=65, check=True)
    log = (folder / "host.log").read_text(encoding="utf-8", errors="replace")
    if re.search(r"VUID-|Validation Error|\[error\]|\[imgui-error\]", log):
        raise AssertionError(f"{folder.name}: host reported an error")
    if "Allocator after unload: buffers=0 images=0" not in log:
        raise AssertionError(f"{folder.name}: host did not confirm clean resource release")
    report = read_json(folder / "runtime.json")
    if report["scriptErrors"] or report["presentationErrors"]:
        raise AssertionError(f"{folder.name}: runtime reported errors")
    return report


def editor_alcove(editor, project, folder, *, capture_view):
    folder.mkdir()
    actions = [{"frame": 3, "command": "play" if capture_view else "save"}]
    task = folder / "editor-actions.json"
    write_json(task, actions)
    command = [
        editor, "--editor-project", project, "--editor-close-policy", "discard",
        "--editor-actions", task, "--runtime-report", folder / "runtime.json",
        "--fixed-frame-step", "--width", "1280", "--height", "720",
        "--qa-camera", "scene", "--qa-light", "scene",
    ]
    command.extend(
        ["--capture-dir", folder / "frames", "--capture-frames", "16", "--capture-fps", "60"]
        if capture_view else ["--smoke-frames", "8"]
    )
    environment = dict(os.environ, AZURERENDER_EDITOR_CONFIG=str(folder / "config"), AZURERENDER_EDITOR_DPI="1")
    report = run_host(folder, command, environment)
    assert report["scene"] == ALCOVE_ID and bool(report["editorPlaying"]) == capture_view, report["scene"]
    assert [action["command"] for action in report["editorActions"]] == [actions[0]["command"]], report["editorActions"]
    assert all(action["passed"] for action in report["editorActions"]), report["editorActions"]
    assert not report["editorWorkspace"]["uiErrors"], report["editorWorkspace"]["uiErrors"]
    if capture_view:
        assert report["editorWorkspace"]["previewSteps"] > 0, folder
        return alcove_samples(folder, 16, report["editorWorkspace"]["image"])
    return report


def player_alcove(player, project, folder):
    folder.mkdir()
    command = [
        player, "--project", project, "--runtime-report", folder / "runtime.json",
        "--fixed-frame-step", "--width", "640", "--height", "360",
        "--qa-camera", "scene", "--qa-light", "scene",
        "--capture-dir", folder / "frames", "--capture-frames", "5", "--capture-fps", "60",
    ]
    report = run_host(folder, command, os.environ.copy())
    assert report["scene"] == ALCOVE_ID and report["fixedSteps"] > 0, report["scene"]
    return alcove_samples(folder, 5)


def alcove_samples(folder, frame_count, viewport=None):
    frames = folder / "frames"
    manifest = read_json(frames / "capture_manifest.json")
    lens = manifest["cameraLens"]
    assert lens["projection"] == "orthographic" and isclose(lens["orthographicHeight"], 4), lens
    assert lens["offsetNdc"] == [0, 0] and manifest["qaCamera"] == "scene", lens
    images = sorted(frames.glob("frame_*.png"))
    assert len(images) == manifest["capturedFrames"] == frame_count, images
    with Image.open(images[-1]) as capture_image:
        width, height = capture_image.size
        view = viewport or {"x": 0, "y": 0, "width": width, "height": height}
        assert view["width"] > 0 and view["height"] > 0, view
        image = capture_image.convert("L")
        pixels_per_metre = view["height"] / lens["orthographicHeight"]
        radius = max(2, round(0.06 * pixels_per_metre))
        regions = []
        for x, y in ALCOVE_POINTS:
            px = round(view["x"] + view["width"] * 0.5 + x * pixels_per_metre)
            py = round(view["y"] + view["height"] * 0.5 - y * pixels_per_metre)
            box = (px - radius, py - radius, px + radius + 1, py + radius + 1)
            assert 0 <= box[0] < box[2] <= width and 0 <= box[1] < box[3] <= height, (box, image.size)
            regions.append(image.crop(box).tobytes())
    return regions


def light_fields_round_trip(expected, actual):
    if isinstance(expected, dict):
        return all(key in actual and light_fields_round_trip(value, actual[key]) for key, value in expected.items())
    if isinstance(expected, list):
        return len(expected) == len(actual) and all(light_fields_round_trip(a, b) for a, b in zip(expected, actual))
    return isclose(expected, actual, rel_tol=0, abs_tol=1e-6) if isinstance(expected, float) else expected == actual


def room_regression(player, folder):
    folder.mkdir()
    room = folder / "project"
    shutil.copytree(ENGINE / "examples" / "npr-room", room,
                    ignore=shutil.ignore_patterns(".azure", "__pycache__", "Recovery"))
    replay = room / "tests" / "room-window-replay.json"
    nodes = ("room-window-open-sky", "room-window-coastal-horizon", "room-window-rain", "room-window-sash")
    trace = folder / "pose-request.json"
    write_json(trace, {"frameLimit": 360, "nodes": [{"id": node} for node in nodes]})
    command = [
        player, "--project", room / "project.azureproject", "--game-actions", replay,
        "--runtime-report", folder / "runtime.json", "--save-root", folder / "profile",
        "--fixed-frame-step", "--smoke-frames", "360", "--width", "640", "--height", "360",
    ]
    report = run_host(folder, command, dict(os.environ, AZURE_RENDER_POSE_TRACE=str(trace)))
    levels = list(dict.fromkeys(row["levelReference"] for row in report["routeFrames"] if row["levelReference"]))
    assert levels == [
        "assets:/boot.azurelevel", "assets:/asset-load.azurelevel", "assets:/entry.azurelevel",
        "assets:/transition.azurelevel", "assets:/room.azurelevel",
    ], levels
    assert report["replayedActions"] == len(read_json(replay)["actions"]), report["replayedActions"]
    assert all(not any(row[key] for key in ("loadError", "scriptErrors", "presentationErrors"))
               for row in report["routeFrames"]), "Room reported an error during replay"
    rendered = [json.loads(line)["nodes"] for line in (folder / "pose-frames.jsonl").read_text(encoding="utf-8").splitlines()]
    assert rendered and all((nodes[0] in row) != (nodes[1] in row) for row in rendered), "Window backgrounds were not exclusive"
    weather = [key for key, _ in groupby((nodes[1] in row, nodes[2] in row) for row in rendered)]
    assert weather == [(False, False), (False, True), (True, True)], weather
    sash = [key for key, _ in groupby(row[nodes[3]]["animation"]["clip"] for row in rendered)]
    assert sash == [0, 1, 2, 3, 0], sash
    return {"levels": levels, "actions": report["replayedActions"], "weather": weather,
            "sashClips": sash, "poseFrames": len(rendered), "cleanAllocatorExit": True}


def run_alcove_integration(editor, player, root):
    baseline_path = ENGINE / "docs/acceptance/npr-room/evidence/2026-12-03/window-light-exhibit-l1.json"
    baseline = read_json(baseline_path)
    assert hashlib.sha256((EXAMPLE / "exhibit.azurelevel").read_bytes().replace(b"\r\n", b"\n")).hexdigest() == baseline["levelSHA256"]
    root.mkdir()
    on_root, off_root = root / "on-project", root / "off-project"
    on_root.mkdir()
    project = on_root / "alcove.azureproject"
    shutil.copyfile(EXAMPLE / project.name, project)
    level = on_root / ALCOVE_FILE
    shutil.copyfile(EXAMPLE / ALCOVE_FILE, level)
    original = read_json(level)
    original_bytes = level.read_bytes()
    editor_alcove(editor, project, root / "editor-save", capture_view=False)
    saved = read_json(level)
    assert level.read_bytes() != original_bytes, "Editor did not write the level"
    assert len(saved["lights"]) == 1 and light_fields_round_trip(original["lights"][0], saved["lights"][0]), saved["lights"]
    saved_sha = hashlib.sha256(level.read_bytes()).hexdigest()
    off_root.mkdir()
    off_project = off_root / project.name
    shutil.copyfile(project, off_project)
    dark = deepcopy(saved)
    dark["lights"][0]["enabled"] = False
    write_json(off_root / ALCOVE_FILE, dark)
    lighting = {}
    for name, host, executable in (("editor", editor_alcove, editor), ("player", player_alcove, player)):
        options = {"capture_view": True} if name == "editor" else {}
        off = host(executable, off_project, root / f"{name}-off", **options)
        on = host(executable, project, root / f"{name}-on", **options)
        inside = median(new - old for old, new in zip(off[0], on[0], strict=True))
        outside = max(abs(new - old) for old, new in zip(off[1], on[1], strict=True))
        lighting[name] = {"insideMedianIncrease": inside, "outsideMaxDifference": outside}
    result = {
        "editorSHA256": hashlib.sha256(editor.read_bytes()).hexdigest(),
        "playerSHA256": hashlib.sha256(player.read_bytes()).hexdigest(),
        "reusedExhibit": {"window": baseline["window"], "frames": 2 * baseline["framesPerCase"], "levelSHA256": baseline["levelSHA256"]},
        "savedLevelSHA256": saved_sha,
        "lightFieldsPreserved": True,
        "alcoveWorldSamples": ALCOVE_POINTS,
        "lighting": lighting,
        "alcoveCleanAllocatorExits": 5,
    }
    write_json(root / "measurements.json", result)
    assert all(row["insideMedianIncrease"] >= 8 and row["outsideMaxDifference"] <= 1
               for row in lighting.values()), lighting
    assert abs(lighting["editor"]["insideMedianIncrease"] - lighting["player"]["insideMedianIncrease"]) <= 16, lighting
    assert hashlib.sha256(level.read_bytes()).hexdigest() == saved_sha, "Playback modified the saved level"
    result["roomRegression"] = room_regression(player, root / "room")
    write_json(root / "measurements.json", result)
    print(json.dumps(result))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--editor", type=Path, help="run the alcove integration and the Room window regression")
    args = parser.parse_args()
    player = args.player.resolve(strict=True)
    root = args.output.resolve()
    if args.editor:
        run_alcove_integration(args.editor.resolve(strict=True), player, root)
        return
    root.mkdir()
    (root / "project").mkdir()
    shutil.copyfile(EXAMPLE / "project.azureproject", root / "project" / "project.azureproject")
    source = (EXAMPLE / "exhibit.azurelevel").read_bytes()
    level = json.loads(source)
    dark_level = deepcopy(level)
    dark_level["lights"][0]["enabled"] = False
    off = capture(player, root, dark_level, "off")
    on = capture(player, root, level, "on")
    deltas = [measure(off_path, on_path) for off_path, on_path in zip(off, on)]
    result = {
        "playerSHA256": hashlib.sha256(player.read_bytes()).hexdigest(),
        "levelSHA256": hashlib.sha256(source).hexdigest(),
        "frameSize": SIZE,
        "framesPerCase": FRAMES,
        "insideBoxPixels": INSIDE_BOX,
        "outsideBoxPixels": OUTSIDE_BOX,
        "minInsideMedianIncrease": min(frame["insideMedianIncrease"] for frame in deltas),
        "maxOutsideDifference": max(frame["outsideMaxDifference"] for frame in deltas),
        "cleanAllocatorExits": 2,
    }
    write_json(root / "measurements.json", result)
    if result["minInsideMedianIncrease"] < 8 or result["maxOutsideDifference"] > 1:
        raise AssertionError(f"Window fill outside the accepted luminance range: {result}")
    print(json.dumps(result))


if __name__ == "__main__":
    main()
