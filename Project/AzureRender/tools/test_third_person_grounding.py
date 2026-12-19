"""Replay the original Explorer and Guide courtyard with a measurable ramp."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

ENGINE = Path(__file__).resolve().parents[1]
SOURCE = ENGINE / "assets_public/third_person/game"
FRAMES = 430
RAMP_CENTER = [0, -.04, -1.7]
RAMP_SCALE = [1., .10, 2.3]
RAMP_ANGLE = 2.5
SENSITIVITY = .18
ACTIONS = [
    (20, "W", True), (180, "W", False),
    (190, "orbit", 1000), (210, "orbit", -1000),
    (238, "S", True), (375, "S", False),
]


def read(path):
    return json.loads(path.read_bytes())


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def prepare(root, swing, terrain):
    root.mkdir(parents=True, exist_ok=True)
    game = root / "game"
    shutil.copytree(SOURCE, game, ignore=shutil.ignore_patterns(".azure"))
    assets = game / "assets"
    courtyard = read(assets / "courtyard.azurelevel")
    nodes = {node["id"]: node for node in courtyard["nodes"]}
    for name in ("hero", "guide"):
        mesh = read(assets / ("hero.gltf" if name == "hero" else "guide.gltf"))
        assert mesh["asset"]["extras"]["license"] == "CC0-1.0"
    nodes["hero"]["components"]["azure.animator"]["data"]["asset"] = "assets:/grounding.json"
    nodes["camera"]["components"]["azure.third-person-camera"]["data"]["sensitivity"] = SENSITIVITY
    transform = nodes["ramp"]["components"]["azure.transform"]["data"]
    if terrain == "platform":
        transform.update(translation=[0,.06,-2.1], rotation=[0,0,0], scale=[1.,.10,1.2])
    else:
        transform.update(translation=RAMP_CENTER, rotation=[RAMP_ANGLE,0,0], scale=RAMP_SCALE)
    courtyard["nodes"].remove(nodes["step"])
    write(assets / "courtyard.azurelevel", courtyard)
    graph = read(assets / "locomotion.json")
    graph.update(schemaVersion=2, locomotion={
        "schemaVersion": 1, "smoothingSeconds": .10,
        "samples": [{"clip": 0, "speed": 0, "duration": 1}, {"clip": 1, "speed": 2, "duration": 1}],
    })
    footprint = {"minimumWeight": .75, "bindBand": .021, "maximumLift": .065}
    if swing:
        footprint["swingClearance"] = {
            "maximumLift": .12, "probeRadius": .10, "maximumGrade": .05,
            "stepAware": True, "landingTransfer": True,
        }
    graph["footPlant"] = {
        "schemaVersion": 1, "acquire": .62, "release": .43, "releaseSeconds": .11,
        "maximumCorrection": .30, "probeDistance": .18, "soleFootprint": footprint,
        "legs": [{"joints": [f"{side}-thigh", f"{side}-calf", f"{side}-foot"],
                  "sole": [0, -.09, -.26], "heel": [0, -.09, .1],
                  "supportOffsets": [[x, -.09, z] for x in (-.095, .095) for z in (-.26, .1)]}
                 for side in ("left", "right")],
        "contacts": [{"clip": 0, "left": [0, 1], "right": [0, 1]},
                     {"clip": 1, "left": [.40, .60], "right": [.90, .10]}],
    }
    write(assets / "grounding.json", graph)
    events = []
    for frame, action, value in ACTIONS:
        if action == "orbit":
            events.append({"frame": frame, "action": "camera", "x": value, "y": 0, "scroll": 0})
        else:
            events.append({"frame": frame, "action": "key", "key": ord(action), "down": value})
    write(root / "input.json", {"schemaVersion": 1, "actions": events})
    return game / "project.azureproject"


def replay(executable, root, capture, timeout):
    project = root / "game/project.azureproject"
    command = [str(executable), "--project", str(project), "--width", "960", "--height", "540",
               "--fixed-frame-step", "--capture-fps", "60", "--runtime-report", str(root/"runtime.json"),
               "--game-actions", str(root/"input.json")]
    if capture:
        command.extend(["--capture-dir", str(root/"frames"), "--capture-frames", str(FRAMES)])
    else:
        command.extend(["--smoke-frames", str(FRAMES)])
    write(root/"command.json", command)
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = 0
    with (root/"player.log").open("wb") as log:
        subprocess.run(command, cwd=root, stdout=log, stderr=log, startupinfo=info, timeout=timeout, check=True)
    log = (root/"player.log").read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log
    assert all(error not in log for error in ("VUID-", "Validation Error", "SYNC-HAZARD"))
    report = read(root/"runtime.json")
    assert not (report["scriptErrors"] or report["presentationErrors"]), report["presentationErrors"]
    assert len(report["routeFrames"]) == FRAMES and report["replayedActions"] == len(ACTIONS)
    assert report["replayDelayedFrames"] == 0
    if capture:
        manifest = read(root/"frames/capture_manifest.json")
        assert [manifest[k] for k in ("capturedFrames", "renderedFrames", "fps")] == [FRAMES, FRAMES, 60]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--capture", action="store_true")
    parser.add_argument("--terrain", choices=("ramp","platform"), default="ramp")
    parser.add_argument("--timeout", type=float, default=420)
    args = parser.parse_args()
    root = args.output.resolve()
    exe = args.executable.resolve()
    for name in ("off", "on"):
        prepare(root/name, swing=name == "on", terrain=args.terrain)
        replay(exe, root/name, args.capture, args.timeout)
    with exe.open("rb") as stream:
        player_digest = hashlib.file_digest(stream, "sha256").hexdigest()
    write(root/"capture.json", {"playerSHA256": player_digest, "frames": FRAMES,
                               "captured": args.capture, "terrain": args.terrain})


if __name__ == "__main__":
    main()
