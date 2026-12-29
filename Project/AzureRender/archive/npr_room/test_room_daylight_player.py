"""Verify NPR Room daylight, weather, and separate cold starts in Player."""

import argparse
from datetime import datetime
from itertools import groupby
import json
import os
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess

import numpy as np
from PIL import Image

from tools.bind_animation_actions import read_json
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.window_rain import FADE_SECONDS, SPEED
from tools.npr_room.test_room_layer_restart import LEVELS, SASH, clip_edges, stage, verify_cues
from tools.npr_room.test_room_window_rain_player import (
    CAPTURE_SIZE, DROP_JOINTS, FOREGROUND_ROOM, FRAME_ROOM, GESTURES, PANE_ROOM, RAIN,
    check_room_colors, check_room_rain, room_actions,
)

SCENERY = ("room-window-open-sky", "room-window-coastal-horizon")
CUPS = ("room-cup-default", "room-cup-purchased")
SLOTS = ("room-first-points", "room-purchases", "room-cup-layout", "room-window-selection")
SKY = "room-window-dusk"
DAYLIGHT, AUTOMATIC = "room-toggle-daylight", "room-auto-daylight"
PHASE_CLIP = {"morning": 0, "dusk": 2}
FULL_FRAMES, MANUAL_FRAMES, AUTO_FRAMES = 675, 270, 205
DRY_SWITCHES, WET_SWITCHES = (390, 430), (184, 223)
AUTO_SWITCH = 66
CUP_REGION = np.s_[505:560, 587:636]


def daylight_phase(when):
    return "morning" if 6 <= when.hour < 18 else "dusk"


def verify_binding(project):
    level = read_json(project.parent / "assets/room.azurelevel")
    light, = (light for light in level["lights"] if light["id"] == "room-daylight")
    assert level["renderSettings"]["sceneLighting"] and light["shape"]["type"] == "directional"
    nodes = {node["id"]: node["components"] for node in level["nodes"]}
    assert nodes[light["nodeId"]]["azure.script"]["data"]["asset"] == "assets:/room-daylight.lua"
    graph_ref = nodes[SKY]["azure.animator"]["data"]["asset"]
    graph = read_json(project.parent / "assets" / graph_ref.removeprefix("assets:/"))
    assert {state["name"]: state["clip"] for state in graph["states"] if state["name"] in PHASE_CLIP} == PHASE_CLIP
    bindings = read_json(project)["runtime"]["input"]
    for action in (DAYLIGHT, AUTOMATIC):
        key, = bindings[action]
        assert [name for name, codes in bindings.items() if key in codes] == [action]


def add_keys(replay, project, extra):
    keys = read_json(project)["runtime"]["input"]
    for frame, action in extra:
        key, = keys[action]
        replay["actions"].extend({"frame": frame + offset, "action": "key", "key": key, "down": offset == 0}
                                 for offset in (0, 1))
    replay["actions"].sort(key=lambda entry: entry["frame"])
    return replay


def save_inputs(profile):
    return {slot: next(profile.glob(f"project-*/save-{slot}.json")) for slot in SLOTS}


def profile_hashes(profile):
    return {slot: digest(path) for slot, path in save_inputs(profile).items()}


def read_daylight(profile):
    path, = profile.glob("project-*/save-room-daylight.json")
    return read_json(path)["payload"]


def check_profile(trace, scenery):
    poses = [json.loads(line)["nodes"] for line in trace.read_bytes().splitlines()]
    scenes = [next(scene for scene in SCENERY if scene in nodes) for nodes in poses]
    assert [scene for scene, _ in groupby(scenes)] == [SCENERY[index] for index in scenery]
    assert all(CUPS[0] not in nodes and CUPS[1] in nodes for nodes in poses)
    bounds = poses[0][CUPS[1]]["worldBounds"]
    assert all(nodes[CUPS[1]]["worldBounds"] == bounds for nodes in poses)
    return bounds


def rgb(captures, frame):
    with Image.open(captures[frame - 1]) as image:
        assert image.size == CAPTURE_SIZE, image.size
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def check_daylight(captures, room, delay):
    start, end = DRY_SWITCHES
    frames = [frame + delay for frame in (start - 4, start + 14, start + 34, end + 34)]
    morning, middle, dusk, restored = (rgb(captures, frame) for frame in frames)
    cup = int(np.count_nonzero(np.max(np.abs(morning[CUP_REGION] - dusk[CUP_REGION]), axis=-1) >= 6))
    pane = dusk[PANE_ROOM] - morning[PANE_ROOM]
    pane_pixels = int(np.count_nonzero(np.max(np.abs(pane), axis=-1) >= 6))
    ratio = float(np.sum((middle[PANE_ROOM] - morning[PANE_ROOM]).astype(float) * pane)
                  / np.sum(pane.astype(float) ** 2))
    assert cup >= 100 and pane_pixels >= pane.shape[0] * pane.shape[1] // 2, (cup, pane_pixels)
    assert .2 < ratio < .8, ratio
    returned = max(int(np.max(np.abs(morning[roi] - restored[roi]))) for roi in (CUP_REGION, PANE_ROOM))
    guards = max(int(np.max(np.abs(morning[roi] - dusk[roi]))) for roi in (FOREGROUND_ROOM, FRAME_ROOM))
    assert returned <= 1 and guards <= 1, (returned, guards)
    wet = [delay + 217, delay + 220]
    for frame in wet:
        clips = {item["node"]: item["clip"] for item in room[frame]["animations"]}
        assert clips[SKY] == PHASE_CLIP["dusk"] and clips[RAIN] == 3, clips
    wet_motion = int(np.count_nonzero(np.max(np.abs(rgb(captures, wet[0])[PANE_ROOM]
                                                   - rgb(captures, wet[1])[PANE_ROOM]), axis=-1) > 6))
    assert wet_motion >= 80, wet_motion
    return {"frames": frames, "cupPixelsChangedBySixCodes": cup, "panePixelsChangedBySixCodes": pane_pixels,
            "halfTimeColorRatio": ratio, "returnMaxCodeDifference": returned, "guardMaxCodeDifference": guards,
            "wetDuskFrames": wet, "wetDuskMovingPixels": wet_motion,
            "frameSHA256": {str(frame): digest(captures[frame - 1]) for frame in (*frames, *wet)}}


def capture(player, project, resources, profile, output, replay_data, frames, cache, *, engine_resources=None):
    output.mkdir()
    runtime, replay, request, trace, images = (output / name for name in
        ("runtime.json", "actions.json", "pose-request.json", "pose-frames.jsonl", "frames"))
    write(replay, replay_data)
    nodes = [SASH, "room-window-frame", *SCENERY, *CUPS, SKY]
    write(request, {"frameLimit": frames, "nodes": [
        *({"id": name} for name in nodes), {"id": RAIN, "joints": DROP_JOINTS},
    ]})
    command = [player, "--project", project, "--resource-root", resources, "--save-root", profile,
               "--runtime-report", runtime, "--game-actions", replay, "--capture-dir", images,
               "--capture-frames", str(frames), "--capture-fps", "60",
               "--width", str(CAPTURE_SIZE[0]), "--height", str(CAPTURE_SIZE[1]),
               "--qa-camera", "scene", "--qa-light", "scene"]
    write(output / "command.json", [str(value) for value in command])
    env = dict(os.environ, PATH=str(resources) + os.pathsep + os.environ["PATH"],
               AZURERENDER_RESOURCE_ROOT=str(engine_resources or resources), AZURE_RENDER_POSE_TRACE=str(request))
    log = output / "player.log"
    cache_bytes, cache_hash = cache.stat().st_size, digest(cache)
    started = datetime.now()
    with log.open("wb") as console:
        subprocess.run(command, env=env, cwd=output, stdout=console, stderr=subprocess.STDOUT, timeout=110, check=True)
    ended = datetime.now()
    text = log.read_text(encoding="utf-8", errors="replace")
    assert f"Rendered frames: {frames}" in text and "Allocator after unload: buffers=0 images=0" in text
    assert not re.search(r"VUID-|Validation Error|\[error\]", text)
    loaded = re.search(r"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+)", text)
    assert loaded and int(loaded[1]) == cache_bytes - 52
    report = read_json(runtime)
    assert report["replayedActions"] == len(replay_data["actions"])
    rows = report["routeFrames"]
    visits = tuple(dict.fromkeys(row["levelReference"] for row in rows))
    assert len(rows) == frames and visits == LEVELS and report["scene"] == "room"
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert all(not any(row[name] for name in ("loadError", "scriptErrors", "presentationErrors")) for row in rows)
    views = {(tuple(row["camera"]), tuple(row["target"])) for row in rows if row["levelReference"] == LEVELS[-1]}
    assert len(views) == 1, views
    captures = sorted(images.glob("frame_*.png"))
    assert len(captures) == frames
    proof = {"renderedFrames": frames, "cameraPose": list(views)[0],
             "replayedActions": report["replayedActions"], "cleanAllocatorExit": True,
             "cacheProfile": f"{int(loaded[2]):x}", "cacheLoadedSHA256": cache_hash, "reportSHA256": digest(runtime),
             "poseTraceSHA256": digest(trace), "actionsSHA256": digest(replay),
             "wallTime": [value.isoformat(timespec="seconds") for value in (started, ended)]}
    return report, trace, captures, proof


def check_cold(result, expected_start=None):
    report, trace, captures, proof = result
    bounds = check_profile(trace, (1,))
    edges = clip_edges(report["routeFrames"], SKY)
    assert edges[0][1] in PHASE_CLIP.values(), edges
    if expected_start is not None:
        assert edges[0][1] == PHASE_CLIP[expected_start], edges
    frame = edges[0][0] + 8
    assert all(switch > frame for switch, _ in edges[1:]), edges
    return {**proof, "cupBounds": bounds, "daylightClips": edges, "initialFrame": frame,
            "initialFrameSHA256": digest(captures[frame - 1])}


def phase_candidates(proof):
    return {PHASE_CLIP[daylight_phase(datetime.fromisoformat(stamp))] for stamp in proof["wallTime"]}


def run(player, project, resources, output, cache_seed, save_seed, *, engine_resources=None):
    verify_binding(project)
    output.mkdir()
    staged, sources = stage(project, output / "room")
    profile = output / "profile"
    seeds = profile_hashes(save_seed)
    for path in save_inputs(save_seed).values():
        destination = profile / path.relative_to(save_seed)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, destination)
    cache = staged.parent / ".azure/cache/vulkan" / cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(cache_seed, cache)
    seed_hash = digest(cache_seed)

    raw_route = output / "baseline-actions.json"
    room_actions(project, raw_route)
    baseline = read_json(raw_route)
    manual_phase = "dusk"
    extra = [(6, "room-cycle-window-view"),
             *((frame, DAYLIGHT) for frame in (*WET_SWITCHES, *DRY_SWITCHES, 475))]
    actions = add_keys(baseline, project, extra)
    report, trace, frames, full = capture(player, staged, resources, profile, output / "full",
                                           actions, FULL_FRAMES, cache, engine_resources=engine_resources)
    cues = verify_cues(report, frame_count=FULL_FRAMES, offsets=GESTURES)
    timing, groups, rain = check_room_rain(report, trace)
    weather = check_room_colors(frames, timing, groups, cues["cues"], frame_count=FULL_FRAMES)
    room = {row["frame"]: row for row in report["routeFrames"] if row["levelReference"] == LEVELS[-1]}
    visual = check_daylight(frames, room, report["replayDelayedFrames"])
    bounds = check_profile(trace, (1, 0, 1))
    full_edges = clip_edges(report["routeFrames"], SKY)
    assert full_edges[0][1] == 0 and full_edges[-1][1] == PHASE_CLIP[manual_phase], full_edges
    assert read_daylight(profile) == [1, "manual", manual_phase]
    assert profile_hashes(profile) == seeds

    startup = read_json(project.parent / "tests/room-window-replay.json")["actions"][:6]
    auto_actions = [(AUTO_SWITCH, AUTOMATIC)]
    if daylight_phase(datetime.now()) == manual_phase:
        auto_actions.insert(0, (25, DAYLIGHT))
    manual_route = add_keys({"schemaVersion": 1, "actions": list(startup)}, project, auto_actions)
    manual = check_cold(capture(player, staged, resources, profile, output / "manual-cold",
                                manual_route, MANUAL_FRAMES, cache, engine_resources=engine_resources), manual_phase)
    assert manual["daylightClips"][-1][1] in phase_candidates(manual), manual
    assert len(manual["daylightClips"]) >= 3, manual
    assert read_daylight(profile) == [1, "automatic"]

    auto_route = {"schemaVersion": 1, "actions": startup}
    auto = check_cold(capture(player, staged, resources, profile, output / "automatic-cold",
                              auto_route, AUTO_FRAMES, cache, engine_resources=engine_resources))
    assert len(auto["daylightClips"]) == 1 and auto["daylightClips"][0][1] in phase_candidates(auto), auto
    assert read_daylight(profile) == [1, "automatic"] and profile_hashes(profile) == seeds
    assert manual["cupBounds"] == auto["cupBounds"] == bounds
    assert profile_hashes(save_seed) == seeds and digest(cache_seed) == seed_hash
    assert all(digest(path) == sha for path, sha in sources.items())
    write(output / "source-inputs.json", {str(path): sha for path, sha in sources.items()})
    write(output / "verification.json", {
        "full": {**full, "daylightClips": full_edges}, "daylight": visual, "manualPhase": manual_phase,
        "manualCold": manual, "automaticCold": auto, "restoredSaveSHA256": seeds, "cues": cues,
        "weather": {**timing, **rain, **weather}, "playerSHA256": digest(player), "cacheSeedSHA256": seed_hash,
    })
    print(json.dumps({"daylight": visual, "manualCold": manual["daylightClips"], "automaticCold": auto["daylightClips"]}))


def weather_matrix(report, trace, *, cold=False):
    room = [row for row in report["routeFrames"] if row["levelReference"] == LEVELS[-1]]
    poses = [json.loads(line)["nodes"] for line in trace.read_bytes().splitlines()]
    assert len(room) == len(poses) and poses
    cases, switches, steps, dry_handoffs = {}, [], [], []
    prior, previous_clip = None, None
    for route, nodes in zip(room, poses, strict=True):
        frame = route["frame"]
        tracks = {animation["node"]: animation for animation in route["animations"]}
        view, = (label for label, node in zip(("sky", "coast"), SCENERY, strict=True) if node in nodes)
        phase = {0: "morning", 2: "dusk"}.get(tracks[SKY]["clip"])
        clip = tracks[RAIN]["clip"]
        weather = {1: "dry", 3: "wet"}.get(clip)
        dry_handoff = clip == 1 and RAIN in nodes
        if dry_handoff:
            # The zero-opacity dry clip is published one update before node hiding.
            assert previous_clip == 4, (frame, previous_clip)
            dry_handoffs.append(frame)
        else:
            assert (RAIN in nodes) == (clip != 1), (frame, clip)
        previous_clip = clip
        if phase and weather and not dry_handoff:
            key = f"{view}-{phase}-{weather}"
            cell = cases.setdefault(key, {"firstFrame": frame, "frames": 0})
            cell["frames"] += 1
        if RAIN not in nodes:
            prior = None
            continue
        bounds = nodes[RAIN]["worldBounds"]
        assert bounds["min"][0] - nodes["room-window-frame"]["worldBounds"]["max"][0] > .01
        drops = nodes[RAIN]["joints"]
        assert [drop["index"] for drop in drops] == DROP_JOINTS
        current = [drop["world"][13] for drop in drops]
        assert abs(nodes[RAIN]["animation"]["seconds"] - tracks[RAIN]["time"]) < 1e-6
        if prior:
            old_frame, old_view, old_clip, before = prior
            assert frame == old_frame + 1
            step = median(y - x for x, y in zip(before, current, strict=True))
            steps.append(step)
            if view != old_view:
                assert old_clip == clip == 3 and abs(step + SPEED / 60) < .0008
                switches.append({"frame": frame, "phase": phase, "from": old_view, "to": view, "verticalStep": step})
        prior = frame, view, clip, current
    edges = clip_edges(room, RAIN)
    if cold:
        assert set(cases) == {"coast-dusk-wet"} and [clip for _, clip in edges] == [3], (cases, edges)
        assert next(iter(cases.values()))["firstFrame"] == room[0]["frame"]
    else:
        expected = {f"{view}-{phase}-{weather}" for view in ("sky", "coast")
                    for phase in ("morning", "dusk") for weather in ("dry", "wet")}
        assert cases.keys() == expected, (cases.keys(), expected)
        assert next(iter(cases)) == "coast-morning-dry", cases
        assert [clip for _, clip in edges] == [1, 2, 3, 4, 1, 2, 3], edges
        assert {(row["phase"], row["from"], row["to"]) for row in switches} == {
            (phase, start, end) for phase in ("morning", "dusk") for start, end in (("sky", "coast"), ("coast", "sky"))}
    fades = [edges[index + 1][0] - start + 1 for index, (start, clip) in enumerate(edges) if clip in (2, 4)]
    assert all(length == round(FADE_SECONDS * 60) for length in fades), fades
    regular = [value for value in steps if abs(value + SPEED / 60) < .0008]
    assert steps and len(regular) >= .95 * len(steps), (len(regular), len(steps))
    return {"cells": cases, "rainClips": edges, "fadeSteps": fades, "dryVisibilityHandoffFrames": dry_handoffs,
            "wetScenerySwitches": switches, "rainMotionSteps": len(steps),
            "medianVerticalStep": median(regular)}


def run_weather_matrix(player, source, resources, output, cache_seed, save_seed, engine_resources):
    from tools.npr_room.test_room_cup_window_player import (
        COAST, DEFAULT, PRICE, SELECTED, mark, session, slot, verify_balance, verify_rendered,
    )
    from tools.npr_room.test_room_layer_restart import ACTOR, GROUP_OFFSETS, verify_pose

    verify_binding(source)
    output.mkdir()
    project, sources = stage(source, output / "room")
    profile = output / "profile"
    seeds = profile_hashes(save_seed)
    for path in save_inputs(save_seed).values():
        target = profile / path.relative_to(save_seed)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    assert slot(profile, "room-weather") is None
    cache = project.parent / ".azure/cache/vulkan" / cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(cache_seed, cache)
    cache_hash = digest(cache_seed)
    model = read_json(project.parent / "assets/room-character.gltf")
    graph = read_json(project.parent / "assets/room-character-motion.json")
    joints = [index for index, node in enumerate(model["nodes"]) if node["name"] in ("left-arm", "spine", "head")]
    trace_nodes = [{"id": SKY}, {"id": RAIN, "joints": DROP_JOINTS}, {"id": ACTOR, "joints": joints}]
    startup = read_json(source.parent / "tests/room-window-replay.json")["actions"][:6]
    actions = [(frame, "room-open-window") for frame in GROUP_OFFSETS]
    actions += [(frame, "room-cycle-window-view") for frame in (8, 154, 215, 227, 277, 292)]
    actions += [(frame, "room-toggle-rain") for frame in (36, 122, 176)]
    actions += [(frame, DAYLIGHT) for frame in (77, 239, 305)]
    route = add_keys({"schemaVersion": 1, "actions": list(startup)}, source, actions)
    primary = output / "matrix"
    observations = []
    with session(player, resources, project, profile, primary, actions=route["actions"], trace_nodes=trace_nodes,
                 engine_resources=engine_resources) as (click, _, call):
        call("wait-frames", frames=440, timeoutMs=20000)
        assert slot(profile, "room-weather") == [1, "wet"] and slot(profile, "room-window-selection") == COAST
        assert read_daylight(profile) == [1, "manual", "dusk"]
        mark(call, observations, "ownedCupInDuskRain", 1, 1)
        click("room-cup-shop-toggle")
        click("room-cup-default-choice")
        assert slot(profile, "room-cup-layout") == DEFAULT and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "defaultCupInDuskRain", 0, 1)
        click("room-cup-offer")
        assert slot(profile, "room-cup-layout") == SELECTED and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "ownedCupReselected", 1, 1)
        click("room-cup-shop-toggle")
    write(primary / "observations.json", observations)
    rendered = verify_rendered(primary, observations)
    assert rendered["gameInputEvents"] == len(route["actions"])
    assert rendered["cacheLoadedBytes"] == cache_seed.stat().st_size - 52
    report = read_json(primary / "runtime.json")
    trace = primary / "pose-frames.jsonl"
    cases = weather_matrix(report, trace)
    cues = verify_cues(report, frame_count=len(report["routeFrames"]), offsets=GROUP_OFFSETS)
    pose = verify_pose(trace, model, graph, gesture_count=4, check_glance=True)
    assert profile_hashes(profile) == seeds

    reopen = output / "cold"
    restored = []
    with session(player, resources, project, profile, reopen, actions=startup, trace_nodes=trace_nodes,
                 engine_resources=engine_resources) as (_, _, call):
        mark(call, restored, "coldDuskRainCoast", 1, 1)
        call("wait-frames", frames=18)
    write(reopen / "observations.json", restored)
    cold = verify_rendered(reopen, restored)
    assert cold["gameInputEvents"] == len(startup)
    cold_matrix = weather_matrix(read_json(reopen / "runtime.json"), reopen / "pose-frames.jsonl", cold=True)
    assert slot(profile, "room-weather") == [1, "wet"] and read_daylight(profile) == [1, "manual", "dusk"]
    assert slot(profile, "room-window-selection") == COAST and verify_balance(profile, PRICE) == 7000
    assert profile_hashes(profile) == profile_hashes(save_seed) == seeds
    assert digest(cache_seed) == cache_hash and all(digest(path) == sha for path, sha in sources.items())
    weather, = profile.glob("project-*/save-room-weather.json")
    write(output / "source-inputs.json", {str(path): sha for path, sha in sources.items()})
    result = {"matrix": cases, "firstRun": rendered, "cold": cold, "coldMatrix": cold_matrix,
              "cues": cues, "pose": pose, "balance": 7000, "saveSHA256": seeds,
              "weatherSaveSHA256": digest(weather), "cacheSeedSHA256": cache_hash,
              "privateCacheSHA256": digest(cache), "playerSHA256": digest(player)}
    write(output / "verification.json", result)
    print(json.dumps({"matrix": cases, "cold": cold_matrix, "balance": 7000}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "project", "resources", "output", "cache-seed", "save-seed"):
        parser.add_argument("--" + arg, type=lambda value: Path(value).resolve(), required=True)
    parser.add_argument("--weather-matrix", action="store_true")
    parser.add_argument("--engine-resources", type=lambda p: Path(p).resolve(strict=True))
    arguments = vars(parser.parse_args())
    matrix = arguments.pop("weather_matrix")
    engine_resources = arguments.pop("engine_resources")
    if matrix:
        run_weather_matrix(player=arguments["player"], source=arguments["project"], resources=arguments["resources"],
                           output=arguments["output"], cache_seed=arguments["cache_seed"],
                           save_seed=arguments["save_seed"], engine_resources=engine_resources)
    else:
        run(**arguments, engine_resources=engine_resources)
