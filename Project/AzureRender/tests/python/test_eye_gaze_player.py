"""Replay the two original eye rigs through the native Player raster pose path."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess

import numpy as np

from project_data import digest, read, save


FRAME_COUNT = 80
CAMERAS = ((-.6, 1.2, 3.8), (.7, 1.2, 3.8))
OFFSET = np.array([.25, -.7, -1.])
EYE_AXES = {
    "operator": ((0, 0, 1), (0, 0, 1)),
    "swivel": ((0, 0, 2), (1, 0, 0)),
}
EYES = {"operator": (5, 6), "swivel": (2, 4)}
JOINTS = {"operator": (2, *EYES["operator"]), "swivel": (0, 1, 2, 3, 4)}
STAGES = (
    ("aim-left", 10, 70), ("aim-right", 22, 71), ("limit", 34, 72),
    ("legacy-one", 46, 74), ("legacy-two", 58, 75), ("legacy-three", 70, 76),
)


def make_asymmetric_rig(path, model):
    quarter_turn = .70710678118
    model["nodes"] = [
        {"name": "rig", "rotation": [0, 0, .382683432, .923879533], "children": [1, 3]},
        {"name": "left-socket", "translation": [-.4, .2, .1], "rotation": [0, quarter_turn, 0, quarter_turn],
         "scale": [1.25, .8, 1.1], "children": [2]},
        {"name": "left-eye", "translation": [0, 0, .12], "scale": [.15, .16, .1], "mesh": 2},
        {"name": "right-socket", "translation": [.4, .2, .1], "rotation": [0, 0, -quarter_turn, quarter_turn],
         "children": [4]},
        {"name": "right-eye", "translation": [.15, 0, 0], "scale": [.15, .16, .1], "mesh": 2},
    ]
    model["animations"] = model["animations"][:1]
    # The existing rest clip keys only the left eye's identity local rotation.
    assert model["animations"][0]["channels"][0]["target"] == {"node": 2, "path": "rotation"}
    save(path, model)


def preset_templates(inspection, node):
    names = {row["name"]: row["path"] for row in inspection["nodes"]}
    fingerprint = inspection["skeletonFingerprint"]
    templates = []
    for angle, caps in ((180, (180, 180)), (12, (12, 0))):
        eyes = [{"path": names[name], "localForward": axis, "maxAngleDegrees": cap}
                for name, axis, cap in zip(("left-eye", "right-eye"), EYE_AXES[node], caps, strict=True)]
        templates.append({"schemaVersion": 4, "id": f"eyes-{angle}", "skeletonFingerprint": fingerprint,
                          "gaze": {"targetModel": "__target__", "eyes": eyes}})
    for version, angle in enumerate((5, 10, 15), 1):
        half = math.radians(angle) / 2
        delta = {"path": names["left-eye"], "rotation": [0, math.sin(half), 0, math.cos(half)]}
        preset = {"schemaVersion": version, "id": f"legacy-{version}", "skeletonFingerprint": fingerprint}
        if version == 3:
            preset["boneLayers"] = [{"id": "left-eye", "bones": [delta]}]
        else:
            preset["bones"] = [delta]
        templates.append(preset)
    return templates


def script(templates):
    lines = ["local rigs = {"]
    for node, options in templates.items():
        encoded = ", ".join("[=[" + json.dumps(option, separators=(",", ":")) + "]=]" for option in options)
        lines.append(f'    ["{node}"] = {{{encoded}}},')
    lines += [
        "}",
        f"local views = {{{','.join('{' + ','.join(map(str, camera)) + '}' for camera in CAMERAS)}}}",
        f"local offset = {{{','.join(map(str, OFFSET))}}}",
        "local function apply(view, preset, weight)",
        "    self:set('azure.transform', 'translation', views[view])",
        "    local camera = self:get('azure.transform', 'translation')",
        "    for node, options in pairs(rigs) do",
        "        local actor = self:find(node)",
        "        local origin = actor:get('azure.transform', 'translation')",
        "        local target = {}",
        "        for axis = 1, 3 do target[axis] = camera[axis] + offset[axis] - origin[axis] end",
        "        local point = string.format('[%.9g,%.9g,%.9g]', target[1], target[2], target[3])",
        """        local expression = string.gsub(options[preset], '"__target__"', point)""",
        "        actor:set('azure.animator', 'expression', expression)",
        "        actor:set('azure.animator', 'expressionWeight', weight)",
        "    end",
        "end",
        "function update(dt)",
        "    if self:pressed('aim-left') then",
        "        self:find('operator'):set('azure.animator', 'state', 'open')",
        "        apply(1, 1, 1)",
        "    elseif self:pressed('aim-right') then apply(2, 1, 1)",
        "    elseif self:pressed('limit') then apply(2, 2, .5)",
        "    elseif self:pressed('legacy-one') then apply(2, 3, 1)",
        "    elseif self:pressed('legacy-two') then apply(2, 4, 1)",
        "    elseif self:pressed('legacy-three') then apply(2, 5, 1)",
        "    end",
        "end",
    ]
    return "\n".join(lines) + "\n"


def prepare(source, project, evidence, probe, env):
    shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure", "Recovery"))
    assets = project / "assets"
    make_asymmetric_rig(assets / "swivel.gltf", read(assets / "operator.gltf"))
    templates = {}
    for node in EYE_AXES:
        inspection = evidence / f"{node}-inspection.json"
        subprocess.run([probe, "--inspect", assets / f"{node}.gltf", inspection], env=env, cwd=evidence,
                       check=True, timeout=12)
        templates[node] = preset_templates(read(inspection), node)
    level = read(assets / "vent.azurelevel")
    console = next(node for node in level["nodes"] if node["id"] == "vent-console")
    console["components"]["azure.transform"]["data"]["translation"] = CAMERAS[0]
    console["components"]["azure.camera"] = {"type": "azure.camera", "version": 2, "data": {}}
    console["components"]["azure.script"]["data"]["asset"] = "assets:/eye-gaze-replay.lua"
    save(assets / "vent.azurelevel", level)
    (assets / "eye-gaze-replay.lua").write_text(script(templates), encoding="utf-8")
    manifest = project / "project.azureproject"
    configuration = read(manifest)
    configuration["runtime"]["input"] = {name: [key] for name, _, key in STAGES}
    save(manifest, configuration)
    save(evidence / "input.json", {"schemaVersion": 1, "actions": [
        {"frame": frame + offset, "action": "key", "key": key, "down": offset == 0}
        for _, frame, key in STAGES for offset in (0, 1)
    ]})
    save(evidence / "pose-request.json", {"frameLimit": FRAME_COUNT, "nodes": [
        {"id": name, "joints": indices} for name, indices in JOINTS.items()
    ]})
    return manifest


def degrees(first, second):
    return math.degrees(math.atan2(np.linalg.norm(np.cross(first, second)), np.dot(first, second)))


def delta_degrees(first, second):
    first, second = np.array(first), np.array(second)
    first, second = first / np.linalg.norm(first), second / np.linalg.norm(second)
    if np.dot(first, second) < 0:
        second = -second
    return math.degrees(4 * math.atan2(np.linalg.norm(first - second), np.linalg.norm(first + second)))


def verify(evidence):
    report = read(evidence / "runtime.json")
    routes = report["routeFrames"]
    trace = evidence / "pose-frames.jsonl"
    poses = [json.loads(row) for row in trace.read_bytes().splitlines()]
    assert len(routes) == len(poses) == FRAME_COUNT and report["replayedActions"] == 2 * len(STAGES)
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert all(not any(row[key] for key in ("loadError", "scriptErrors", "presentationErrors")) for row in routes)
    assert [row["frame"] for row in poses] == list(range(FRAME_COUNT))
    assert [row["frame"] for row in routes] == list(range(1, FRAME_COUNT + 1))
    stage_frames = {name: range(frame + 2, min(frame + 8, FRAME_COUNT)) for name, frame, _ in STAGES}
    shifts = float(np.linalg.norm(np.subtract(routes[25]["camera"], routes[13]["camera"])))
    assert shifts > 1, shifts
    aims, limits, legacy, movements = {}, {}, {}, {}
    for node, axes in EYE_AXES.items():
        def joints(frame):
            registered = {joint["index"]: joint for joint in poses[frame]["nodes"][node]["joints"]}
            assert all(not joint.get("unavailable") for joint in registered.values())
            return registered

        def eye_rotations(frame):
            return [joints(frame)[index]["localRotation"] for index in EYES[node]]

        def expression(frame, weight):
            record = poses[frame]["nodes"][node]["animation"]
            assert record["expressionActive"] and abs(record["expressionWeight"] - weight) < 1e-6, (node, frame)

        aim_errors, directions = [], []
        for name, camera in zip(("aim-left", "aim-right"), CAMERAS, strict=True):
            for frame in stage_frames[name]:
                expression(frame, 1)
                route_camera, route_target = np.array(routes[frame]["camera"]), np.array(routes[frame]["target"])
                assert np.linalg.norm(route_camera - camera) < 1e-5
                assert np.linalg.norm((route_target - route_camera) - [0, 0, -1]) < 1e-5
                target = route_camera + OFFSET
                for index, axis in zip(EYES[node], axes, strict=True):
                    matrix = np.reshape(joints(frame)[index]["world"], (4, 4), order="F")
                    actual = matrix[:3, :3] @ axis
                    aim_errors.append(degrees(actual, target - matrix[:3, 3]))
                    if frame == stage_frames[name].start and index == EYES[node][0]:
                        directions.append(actual)
        aims[node] = max(aim_errors)
        movements[node] = degrees(*directions)
        assert aims[node] < .05 and movements[node] > 5, (node, aims[node], movements[node])
        neutral = eye_rotations(4)
        measured = []
        for frame in stage_frames["limit"]:
            expression(frame, .5)
            left, right = [delta_degrees(a, b) for a, b in zip(neutral, eye_rotations(frame), strict=True)]
            assert abs(left - 6) < .01 and right < .01, (node, frame, left, right)
            measured.append(left)
        limits[node] = [min(measured), max(measured)]
        legacy[node] = {}
        for phase, expected in zip(("legacy-one", "legacy-two", "legacy-three"), (5, 10, 15), strict=True):
            angles = []
            for frame in stage_frames[phase]:
                expression(frame, 1)
                left, right = [delta_degrees(a, b) for a, b in zip(neutral, eye_rotations(frame), strict=True)]
                assert abs(left - expected) < .01 and right < .01, (node, frame, left, right)
                angles.append(left)
            legacy[node][phase] = [min(angles), max(angles)]
    parent = JOINTS["operator"][0]
    def parent_rotation(frame):
        return next(joint["localRotation"] for joint in poses[frame]["nodes"]["operator"]["joints"]
                    if joint["index"] == parent)
    motion = delta_degrees(parent_rotation(13), parent_rotation(25))
    assert motion > 5, motion
    return {"renderedFrames": FRAME_COUNT, "poseFrames": len(poses), "actions": report["replayedActions"],
            "cameraDisplacement": shifts, "maxAimErrorDegrees": aims, "eyeDirectionChangeDegrees": movements,
            "weightedLimitDegrees": limits, "legacyCorrectionDegrees": legacy,
            "operatorParentMotionDegrees": motion, "poseTraceSHA256": digest(trace),
            "runtimeReportSHA256": digest(evidence / "runtime.json")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True)
    parser.add_argument("--cache-seed", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    evidence = args.output.resolve()
    evidence.mkdir()
    env = dict(os.environ, PATH=str(args.resources) + os.pathsep + os.environ["PATH"],
               AZURERENDER_RESOURCE_ROOT=str(args.resources),
               AZURE_RENDER_POSE_TRACE=str(evidence / "pose-request.json"))
    project = prepare(args.fixture, evidence.parent / "projects", evidence, args.probe, env)
    cache = project.parent / ".azure/cache/vulkan" / args.cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(args.cache_seed, cache)
    assert digest(args.cache_seed) == digest(cache)
    command = [args.player, "--project", project, "--game-actions", evidence / "input.json",
               "--save-root", evidence / "profile", "--runtime-report", evidence / "runtime.json",
               "--fixed-frame-step", "--smoke-frames", str(FRAME_COUNT),
               "--width", "640", "--height", "360", "--qa-camera", "scene", "--qa-light", "scene"]
    save(evidence / "command.json", [str(arg) for arg in command])
    with (evidence / "player.log").open("wb") as log:
        subprocess.run(command, cwd=evidence, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=90)
    log = (evidence / "player.log").read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log and f"Rendered frames: {FRAME_COUNT}" in log
    assert not re.search(r"VUID-|Validation Error|\[error\]", log)
    loaded = re.search(r"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+)", log)
    written = re.search(r"Pipeline cache saved: bytes=(\d+), state=([a-z-]+).*?hits=(\d+)", log)
    assert loaded and written and written[2] in ("stored", "retained"), "Vulkan cache did not load and finish"
    assert int(loaded[1]) == args.cache_seed.stat().st_size - 52
    result = verify(evidence)
    result.update(cleanAllocatorExit=True, cacheLoadedBytes=int(loaded[1]), cacheProfile=f"{int(loaded[2]):x}",
                  cacheWrites=written[2], cacheHits=int(written[3]),
                  cacheSeedSHA256=digest(args.cache_seed), cacheAfterSHA256=digest(cache))
    save(evidence / "measurements.json", result)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
