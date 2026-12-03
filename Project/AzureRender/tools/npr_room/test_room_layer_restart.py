"""Verify Room's window-gesture layer reset through the installed Player."""

import argparse
import base64
from bisect import bisect_right
from itertools import groupby
import json
from math import acos, degrees, sin, sqrt
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess

from tools.bind_animation_actions import read_json
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest


ACTOR = "room-layered-character"
CHAIR = "room-seat:chair"
SASH = "room-window-sash"
LEVELS = tuple(f"assets:/{name}.azurelevel" for name in ("boot", "asset-load", "entry", "transition", "room"))
FRAMES = 420
REOPEN_FRAME = 156
STEP = 1 / 60
TOLERANCE = .02
IDENTITY = (0, 0, 0, 1)


def stage(project, directory):
    """Give the normal project private asset metadata and cache paths."""
    directory.mkdir()
    files = subprocess.check_output(["git", "-C", project.parent, "ls-files", "-z", "--", "assets"])
    sources = {project: digest(project)}
    for name in filter(None, files.decode("utf-8").split("\0")):
        relative = Path(name)
        if any(part.casefold() in (".azure", "recovery") for part in relative.parts):
            continue
        source = project.parent / relative
        assert source.resolve(strict=True) == source and source.is_relative_to(project.parent / "assets"), source
        sources[source] = digest(source)
        destination = directory / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        if source.suffix == ".azmeta":
            shutil.copyfile(source, destination)
        else:
            os.link(source, destination)
    assert len(sources) > 1
    staged = directory / project.name
    shutil.copyfile(project, staged)
    return staged, sources


def action_replay(project, destination):
    source = project.parent / "tests/room-window-replay.json"
    route = read_json(source)
    window, = read_json(project)["runtime"]["input"]["room-open-window"]
    assert route["actions"][-1]["frame"] < REOPEN_FRAME
    for frame, down in ((REOPEN_FRAME, True), (REOPEN_FRAME + 1, False)):
        route["actions"].append({"frame": frame, "action": "key", "key": window, "down": down})
    write(destination, route)
    return len(route["actions"])


def clip_edges(rows, node):
    pairs = ((row["frame"], motion["clip"]) for row in rows for motion in row["animations"] if motion["node"] == node)
    return [(next(group)[0], clip) for clip, group in groupby(pairs, key=lambda pair: pair[1])]


def verify_cues(report, *, frame_count=FRAMES, offsets=(12, 88, REOPEN_FRAME)):
    route = report["routeFrames"]
    assert len(route) == frame_count
    visits = tuple(dict.fromkeys(row["levelReference"] for row in route))
    assert visits == LEVELS and report["scene"] == "room", visits
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert all(not any(row[name] for name in ("loadError", "scriptErrors", "presentationErrors")) for row in route)

    actor, chair, sash = (clip_edges(route, node) for node in (ACTOR, CHAIR, SASH))
    assert [clip for _, clip in actor] == [0, 2, 0, 3, 0, 2, 0], actor
    assert [clip for _, clip in chair] == [0, 1, 0, 2, 0, 1, 0], chair
    assert [clip for _, clip in sash] == [0, 1, 2, 3, 0, 1, 2], sash
    cues = []
    delays = report["replayDelayedFrames"]
    for phase, offset in zip((1, 3, 5), offsets, strict=True):
        start, chair_start, cue = actor[phase][0], chair[phase][0], sash[phase][0]
        assert abs(start - (offset + delays)) <= 2, (start, offset, delays)
        assert 13 <= chair_start - start <= 16 and 0 <= cue - chair_start <= 1, (start, chair_start, cue)
        assert cue < sash[phase + 1][0] < actor[phase + 1][0], (sash, actor)
        cues.append({"actor": start, "chair": chair_start, "sash": cue,
                     "sashSettled": sash[phase + 1][0], "actorIdle": actor[phase + 1][0]})
    return {"levelVisits": visits, "cues": cues, "replayDelayedFrames": delays,
            "actorClips": [clip for _, clip in actor], "chairClips": [clip for _, clip in chair],
            "sashClips": [clip for _, clip in sash]}


def unit(values):
    length = sqrt(sum(value * value for value in values))
    return tuple(value / length for value in values)


def dot(first, second):
    return sum(x * y for x, y in zip(first, second, strict=True))


def angle_error(first, second):
    return degrees(2 * acos(min(1, abs(dot(unit(first), unit(second))))))


def multiply(first, second):
    x, y, z, w = first
    X, Y, Z, W = second
    return (w * X + x * W + y * Z - z * Y, w * Y - x * Z + y * W + z * X,
            w * Z + x * Y - y * X + z * W, w * W - x * X - y * Y - z * Z)


def slerp(first, second, amount):
    first, second = unit(first), unit(second)
    cosine = dot(first, second)
    if cosine < 0:
        cosine, second = -cosine, tuple(-value for value in second)
    if cosine >= .9995:
        return unit(tuple((1 - amount) * x + amount * y for x, y in zip(first, second, strict=True)))
    angle = acos(cosine)
    return tuple((sin((1 - amount) * angle) * x + sin(amount * angle) * y) / sin(angle)
                 for x, y in zip(first, second, strict=True))


def accessor(model, index):
    entry = model["accessors"][index]
    view = model["bufferViews"][entry["bufferView"]]
    encoded = model["buffers"][view["buffer"]]["uri"]
    raw = base64.b64decode(encoded.split(",", 1)[1])
    width = {"SCALAR": 1, "VEC4": 4}[entry["type"]]
    assert entry["componentType"] == 5126
    stride = view.get("byteStride", 4 * width)
    start = view.get("byteOffset", 0) + entry.get("byteOffset", 0)
    return [struct.unpack_from("<" + "f" * width, raw, start + row * stride) for row in range(entry["count"])]


def track(model, clip, index):
    animation = model["animations"][clip]
    channel = next(channel for channel in animation["channels"]
                   if channel["target"] == {"node": index, "path": "rotation"})
    sampler = animation["samplers"][channel["sampler"]]
    assert sampler["interpolation"] == "LINEAR"
    times = tuple(row[0] for row in accessor(model, sampler["input"]))
    return times, accessor(model, sampler["output"])


def sample(track_data, seconds):
    keys, quaternions = track_data
    time = keys[0] + seconds % (keys[-1] - keys[0])
    end = bisect_right(keys, time)
    amount = (time - keys[end - 1]) / (keys[end] - keys[end - 1])
    return slerp(quaternions[end - 1], quaternions[end], amount)


def verify_pose(trace, model, graph):
    rows = [json.loads(line)["nodes"][ACTOR] for line in trace.read_bytes().splitlines()]
    assert [clip for clip, _ in groupby(row["animation"]["clip"] for row in rows)] == [0, 2, 0, 3, 0, 2, 0]
    names = {node["name"]: index for index, node in enumerate(model["nodes"])}
    arm, spine = names["left-arm"], names["spine"]
    arm_layer, breath_layer = graph["clipLayers"]
    assert arm_layer["id"] == "left-arm-motion" and arm_layer["restartOn"] == ["reach-window"]
    assert breath_layer["id"] == "breathing" and not breath_layer.get("restartOn")
    swing, breath = track(model, arm_layer["clip"], arm), track(model, breath_layer["clip"], spine)
    x, y, z, w = sample(breath, breath_layer["referenceSeconds"])
    inverse_breath = -x, -y, -z, w
    rest_arm = model["nodes"][arm].get("rotation", IDENTITY)
    rest_spine = model["nodes"][spine].get("rotation", IDENTITY)
    first_wall = rows[0]["animation"]["seconds"]
    assert 0 <= first_wall <= 2 * STEP
    starts, entry_rotations, arm_errors, continuous_errors = [], [], [], []
    previous_clip, layer_origin = 0, None
    for frame, row in enumerate(rows):
        state = row["animation"]
        clip = state["clip"]
        joints = {joint["index"]: joint["localRotation"] for joint in row["joints"]}
        if clip == 2 and previous_clip != 2:
            starts.append(frame)
            assert 0 < state["seconds"] <= STEP + 1e-7, state
            layer_origin = frame * STEP - state["seconds"]
            entry_rotations.append(joints[arm])
        previous_clip = clip
        if clip not in (2, 3) or state["blend"] < 1:
            continue
        elapsed = frame * STEP - layer_origin
        expected_arm = slerp(rest_arm, sample(swing, elapsed * arm_layer["rate"]), arm_layer["weight"])
        overlay = multiply(inverse_breath, sample(breath, first_wall + frame * STEP))
        expected_spine = multiply(rest_spine, slerp(IDENTITY, overlay, breath_layer["weight"]))
        arm_errors.append(angle_error(joints[arm], expected_arm))
        continuous_errors.append(angle_error(joints[spine], expected_spine))
    assert len(starts) == 2 and len(arm_errors) >= 100, (starts, len(arm_errors))
    unchecked_entry_angles = [slerp(rest_arm, sample(swing, (first_wall + frame * STEP) * arm_layer["rate"]),
                                    arm_layer["weight"]) for frame in starts]
    free_running_difference = angle_error(*unchecked_entry_angles)
    assert free_running_difference > .5, free_running_difference
    entry_error = angle_error(*entry_rotations)
    assert max(entry_error, max(arm_errors), max(continuous_errors)) < TOLERANCE, (
        entry_error, max(arm_errors), max(continuous_errors))
    return {"poseFrames": len(rows), "openEntryPoseFrames": starts,
            "entryArmRotations": entry_rotations, "entryArmAngleDifferenceDegrees": entry_error,
            "freeRunningEntryDifferenceDegrees": free_running_difference, "comparisonFrames": len(arm_errors), "armPhaseMaxErrorDegrees": max(arm_errors),
            "continuousBreathingMaxErrorDegrees": max(continuous_errors)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("project", "player", "resources", "cache-seed", "output"):
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args()
    args.project = args.project.resolve(strict=True)
    output = args.output.resolve()
    output.mkdir()
    project, sources = stage(args.project, output / "room")
    graph = read_json(project.parent / "assets/room-character-motion.json")
    model = read_json(project.parent / "assets/room-character.gltf")
    route = output / "actions.json"
    expected_actions = action_replay(args.project, route)
    request = output / "pose-request.json"
    joints = [index for index, node in enumerate(model["nodes"]) if node["name"] in ("spine", "left-arm")]
    write(request, {"frameLimit": FRAMES, "nodes": [{"id": ACTOR, "joints": joints}]})
    cache = project.parent / ".azure/cache/vulkan" / args.cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(args.cache_seed, cache)
    seed_sha = digest(args.cache_seed)
    assert digest(cache) == seed_sha
    trace, report = output / "pose-frames.jsonl", output / "runtime.json"
    command = [args.player, "--project", project, "--resource-root", args.resources,
               "--save-root", output / "save", "--runtime-report", report, "--game-actions", route,
               "--fixed-frame-step", "--smoke-frames", str(FRAMES), "--width", "640", "--height", "360",
               "--qa-camera", "scene", "--qa-light", "scene"]
    write(output / "command.json", [str(item) for item in command])
    env = dict(os.environ, PATH=str(args.resources) + os.pathsep + os.environ["PATH"],
               AZURERENDER_RESOURCE_ROOT=str(args.resources), AZURE_RENDER_POSE_TRACE=str(request))
    log = output / "player.log"
    with log.open("wb") as console:
        subprocess.run(command, env=env, cwd=output, stdout=console, stderr=subprocess.STDOUT, timeout=85, check=True)

    text = log.read_text(encoding="utf-8", errors="replace")
    assert f"Rendered frames: {FRAMES}" in text
    assert "Allocator after unload: buffers=0 images=0" in text
    assert not re.search(r"VUID-|Validation Error|\[error\]", text)
    loaded = re.search(r"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+)", text)
    stored = re.search(r"Pipeline cache saved: bytes=(\d+), state=(stored|retained).*?hits=(\d+)", text)
    assert loaded and stored and int(loaded[1]) == args.cache_seed.stat().st_size - 52
    assert all(digest(source) == sha for source, sha in sources.items())
    assert digest(args.cache_seed) == seed_sha
    runtime = read_json(report)
    assert runtime["replayedActions"] == expected_actions
    measurements = {
        **verify_cues(runtime), **verify_pose(trace, model, graph),
        "playerSHA256": digest(args.player), "renderedFrames": FRAMES,
        "replayedActions": expected_actions, "cleanAllocatorExit": True,
        "cacheProfile": f"{int(loaded[2]):x}", "cacheLoadedBytes": int(loaded[1]),
        "cacheWriteState": stored[2], "cacheHits": int(stored[3]), "cacheSeedSHA256": seed_sha,
        "privateCacheSHA256": digest(cache), "poseTraceSHA256": digest(trace),
        "runtimeReportSHA256": digest(report), "actionSHA256": digest(route),
    }
    write(output / "source-inputs.json", {str(path): sha for path, sha in sources.items()})
    write(output / "measurements.json", measurements)
    print(json.dumps(measurements, indent=2))


if __name__ == "__main__":
    main()
