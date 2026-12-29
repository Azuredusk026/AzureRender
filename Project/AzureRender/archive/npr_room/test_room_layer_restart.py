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
GROUP_OFFSETS = (12, 88, 205, 325)
RESTART_STATES = ["reach-window", "draw-window-shut"]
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
    expected_actor, expected_chair, expected_sash = [0], [0], [0]
    for index in range(len(offsets)):
        opening = index % 2 == 0
        expected_actor.extend((2 if opening else 3, 0))
        expected_chair.extend((1 if opening else 2, 0))
        expected_sash.extend((1, 2) if opening else (3, 0))
    assert [clip for _, clip in actor] == expected_actor, actor
    assert [clip for _, clip in chair] == expected_chair, chair
    assert [clip for _, clip in sash] == expected_sash, sash
    cues = []
    delays = report["replayDelayedFrames"]
    for index, offset in enumerate(offsets):
        phase = 2 * index + 1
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


def verify_restart_binding(graph):
    arm_layer, breathing = graph["clipLayers"]
    assert arm_layer["id"] == "left-arm-motion" and arm_layer["restartOn"] == RESTART_STATES, (
        "Room left arm must restart on both window entries")
    assert breathing["id"] == "breathing" and not breathing.get("restartOn")


def verify_pose(trace, model, graph, *, gesture_count=3, check_glance=False):
    rows = [json.loads(line)["nodes"][ACTOR] for line in trace.read_bytes().splitlines()]
    gestures = [2 if index % 2 == 0 else 3 for index in range(gesture_count)]
    clips = [clip for clip, _ in groupby(row["animation"]["clip"] for row in rows)]
    assert clips == [0, *(clip for gesture in gestures for clip in (gesture, 0))], clips
    names = {node["name"]: index for index, node in enumerate(model["nodes"])}
    arm, spine = names["left-arm"], names["spine"]
    arm_layer, breath_layer = graph["clipLayers"]
    assert arm_layer["id"] == "left-arm-motion" and arm_layer["restartOn"] in ([RESTART_STATES[0]], RESTART_STATES)
    assert breath_layer["id"] == "breathing" and not breath_layer.get("restartOn")
    by_state = {state["name"]: state["clip"] for state in graph["states"]}
    restart_clips = {by_state[state] for state in arm_layer["restartOn"]}
    swing, breath = track(model, arm_layer["clip"], arm), track(model, breath_layer["clip"], spine)
    x, y, z, w = sample(breath, breath_layer["referenceSeconds"])
    inverse_breath = -x, -y, -z, w
    rest_arm = model["nodes"][arm].get("rotation", IDENTITY)
    rest_spine = model["nodes"][spine].get("rotation", IDENTITY)
    first_wall = rows[0]["animation"]["seconds"]
    assert 0 <= first_wall <= 2 * STEP
    starts, entry_rotations, unchecked_close = {2: [], 3: []}, {2: [], 3: []}, []
    arm_errors, continuous_errors = [], []
    previous_clip, origin, open_origin = 0, None, None

    def arm_pose(elapsed):
        return slerp(rest_arm, sample(swing, elapsed * arm_layer["rate"]), arm_layer["weight"])

    for frame, row in enumerate(rows):
        state = row["animation"]
        clip = state["clip"]
        joints = {joint["index"]: joint["localRotation"] for joint in row["joints"]}
        if clip in (2, 3) and previous_clip != clip:
            starts[clip].append(frame)
            assert 0 < state["seconds"] <= STEP + 1e-7, state
            entry_rotations[clip].append(joints[arm])
            if clip in restart_clips:
                origin = frame * STEP - state["seconds"]
            if clip == 2:
                open_origin = origin
            else:
                unchecked_close.append(arm_pose(frame * STEP - open_origin))
        previous_clip = clip
        if clip not in (2, 3) or state["blend"] < 1:
            continue
        overlay = multiply(inverse_breath, sample(breath, first_wall + frame * STEP))
        expected_spine = multiply(rest_spine, slerp(IDENTITY, overlay, breath_layer["weight"]))
        arm_errors.append(angle_error(joints[arm], arm_pose(frame * STEP - origin)))
        continuous_errors.append(angle_error(joints[spine], expected_spine))
    assert len(starts[2]) == 2 and len(arm_errors) >= 100, (starts, len(arm_errors))
    free_running_difference = angle_error(*(arm_pose(first_wall + frame * STEP) for frame in starts[2]))
    entry_error = angle_error(*entry_rotations[2])
    assert free_running_difference > .5, free_running_difference
    assert max(entry_error, max(arm_errors), max(continuous_errors)) < TOLERANCE, (
        entry_error, max(arm_errors), max(continuous_errors))
    result = {"poseFrames": len(rows), "openEntryPoseFrames": starts[2],
              "entryArmRotations": entry_rotations[2], "entryArmAngleDifferenceDegrees": entry_error,
              "freeRunningEntryDifferenceDegrees": free_running_difference, "comparisonFrames": len(arm_errors),
              "armPhaseMaxErrorDegrees": max(arm_errors), "continuousBreathingMaxErrorDegrees": max(continuous_errors)}
    if gesture_count == 4:
        assert 3 in restart_clips and len(starts[3]) == 2
        close_error = angle_error(*entry_rotations[3])
        without_close_reset = angle_error(*unchecked_close)
        spacing = [closing - opening for opening, closing in zip(starts[2], starts[3], strict=True)]
        assert spacing == [76, 120], spacing
        assert close_error < TOLERANCE and without_close_reset > .5, (close_error, without_close_reset)
        result.update(closeEntryPoseFrames=starts[3], closeEntryArmAngleDifferenceDegrees=close_error,
                      noCloseResetDifferenceDegrees=without_close_reset, openToCloseFrames=spacing)
    if check_glance:
        result["headGlance"] = verify_head_glance(rows, model, names["head"], breath_layer, first_wall, gesture_count)
    return result


def verify_head_glance(rows, model, head, layer, first_wall, gesture_count):
    breath = track(model, layer["clip"], head)
    x, y, z, w = sample(breath, layer["referenceSeconds"])
    inverse_breath = -x, -y, -z, w
    rest = model["nodes"][head].get("rotation", IDENTITY)

    def delta(index):
        rotation, = (joint["localRotation"] for joint in rows[index]["joints"] if joint["index"] == head)
        overlay = multiply(inverse_breath, sample(breath, first_wall + index * STEP))
        expected = multiply(rest, slerp(IDENTITY, overlay, layer["weight"]))
        return angle_error(rotation, expected)

    starts, settled, first_blends, peaks, recoveries = [], [], [], [], []
    for active, frames in groupby(range(len(rows)), key=lambda index: rows[index]["animation"]["expressionActive"]):
        span = list(frames)
        if not active:
            continue
        starts.append(span[0])
        first_blends.append(rows[span[0]]["animation"]["blend"])
        assert all(rows[index]["animation"]["blend"] == 1 for index in span), (
            "Head glance must follow the completed base blend", span[0], first_blends[-1])
        first_settled = span[0]
        while first_settled:
            prior = rows[first_settled - 1]["animation"]
            if prior["clip"] != 0 or prior["blend"] < 1:
                break
            first_settled -= 1
        assert 0 <= span[0] - first_settled <= 2, (span[0], first_settled)
        settled.append(first_settled)
        assert all(rows[index]["animation"]["clip"] == 0 for index in span)
        peaks.append(max(delta(index) for index in span if rows[index]["animation"]["blend"] >= 1))
        end = span[-1] + 1
        assert end < len(rows) and not rows[end]["animation"]["expressionActive"]
        if rows[end]["animation"]["clip"] == 0 and rows[end]["animation"]["blend"] >= 1:
            recoveries.append(delta(end))
    assert len(starts) == gesture_count and min(peaks) >= 20, (starts, peaks)
    assert len(recoveries) == gesture_count - 1 and max(recoveries) < TOLERANCE, recoveries
    return {"startPoseFrames": starts, "baseSettledPoseFrames": settled, "firstFrameBlends": first_blends,
            "peakDegrees": peaks, "restoredPhases": len(recoveries),
            "restoredMaxDegrees": max(recoveries)}


def run_group(args):
    from tools.npr_room.test_room_cup_window_player import (
        COAST, DEFAULT, PRICE, SELECTED, mark, save_hashes, session, slot, verify_balance, verify_rendered,
    )
    output = args.output.resolve()
    output.mkdir()
    project, sources = stage(args.project, output / "room")
    model = read_json(project.parent / "assets/room-character.gltf")
    graph = read_json(project.parent / "assets/room-character-motion.json")
    verify_restart_binding(graph)
    seed = args.cup_seed.resolve(strict=True)
    profile = output / "profile"
    for name in save_hashes(seed):
        saved, = seed.glob(f"project-*/save-{name}.json")
        destination = profile / saved.relative_to(seed)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(saved, destination)
    assert save_hashes(profile) == save_hashes(seed) and verify_balance(profile, PRICE) == 7000

    cache_seed = args.cache_seed.resolve(strict=True)
    cache = project.parent / ".azure/cache/vulkan" / cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(cache_seed, cache)
    cache_hash = digest(cache_seed)
    actions = read_json(args.project.parent / "tests/room-window-replay.json")["actions"][:6]
    key, = read_json(project)["runtime"]["input"]["room-open-window"]
    for frame in GROUP_OFFSETS:
        actions.extend(({"frame": frame, "action": "key", "key": key, "down": True},
                        {"frame": frame + 1, "action": "key", "key": key, "down": False}))
    joints = [index for index, node in enumerate(model["nodes"]) if node["name"] in ("left-arm", "spine", "head")]
    route = output / "player"
    observations = []
    scenery_key, = read_json(project)["runtime"]["input"]["room-cycle-window-view"]
    with session(args.player.resolve(), args.resources.resolve(), project, profile, route,
                 actions=actions, trace_nodes=[{"id": ACTOR, "joints": joints}],
                 engine_resources=args.engine_resources) as (click, press, call):
        mark(call, observations, "restoredAtStart", 1, 1)
        call("wait-frames", frames=440, timeoutMs=20000)
        call("input", domain="game", event={"action": "focus", "focused": True})
        press(scenery_key, domain="game")
        assert slot(profile, "room-window-selection") == [1, "open-sky"]
        mark(call, observations, "clearViewSelected", 1, 0)
        press(scenery_key, domain="game")
        assert slot(profile, "room-window-selection") == COAST
        mark(call, observations, "coastalViewSelected", 1, 1)
        click("room-cup-shop-toggle")
        click("room-cup-default-choice")
        assert slot(profile, "room-cup-layout") == DEFAULT and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "defaultSelected", 0, 1)
        click("room-cup-offer")
        assert slot(profile, "room-cup-layout") == SELECTED and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "purchasedCupSelected", 1, 1)
        click("room-cup-shop-toggle")
        assert slot(profile, "room-window-selection") == COAST

    rendered = verify_rendered(route, observations)
    assert rendered["cacheLoadedBytes"] == cache_seed.stat().st_size - 52
    assert rendered["gameInputEvents"] == len(actions) + 5
    report = read_json(route / "runtime.json")
    trace = route / "pose-frames.jsonl"
    cues = verify_cues(report, frame_count=len(report["routeFrames"]), offsets=GROUP_OFFSETS)
    pose = verify_pose(trace, model, graph, gesture_count=4, check_glance=True)
    room_frames = [row["frame"] for row in report["routeFrames"] if row["levelReference"] == LEVELS[-1]]
    glance_frames = [room_frames[index] for index in pose["headGlance"]["startPoseFrames"]]
    settled = [room_frames[index] for index in pose["headGlance"]["baseSettledPoseFrames"]]
    assert all(cue["actorIdle"] <= frame for cue, frame in zip(cues["cues"], settled, strict=True)), settled
    pose["headGlance"].update(startRuntimeFrames=glance_frames, baseSettledRuntimeFrames=settled)
    assert save_hashes(profile) == save_hashes(seed)
    assert digest(cache_seed) == cache_hash and all(digest(path) == sha for path, sha in sources.items())
    write(output / "source-inputs.json", {str(path): sha for path, sha in sources.items()})
    result = {"cues": cues, "pose": pose, "nativeCups": rendered, "balance": 7000,
              "saveSHA256": save_hashes(profile), "playerSHA256": digest(args.player),
              "cacheSeedSHA256": cache_hash, "privateCacheSHA256": digest(cache)}
    write(output / "verification.json", result)
    print(json.dumps(result))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("project", "player", "resources", "cache-seed", "output"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--cup-seed", type=Path)
    parser.add_argument("--engine-resources", type=lambda p: Path(p).resolve(strict=True),
                        help="Project engine mount for the combined replay; shaders keep --resources.")
    args = parser.parse_args()
    args.project = args.project.resolve(strict=True)
    if args.cup_seed is not None:
        run_group(args)
        return
    output = args.output.resolve()
    output.mkdir()
    project, sources = stage(args.project, output / "room")
    graph = read_json(project.parent / "assets/room-character-motion.json")
    verify_restart_binding(graph)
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
