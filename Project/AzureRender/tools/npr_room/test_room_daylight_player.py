"""Verify Room daylight and weather in one standalone Player replay."""

import argparse
from itertools import groupby
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

import numpy as np
from PIL import Image

from tools.bind_animation_actions import read_json
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_room_layer_restart import SASH, stage, verify_cues
from tools.npr_room.test_room_window_rain_player import (
    CAPTURE_SIZE, DROP_JOINTS, GESTURES, PANE_ROOM, RAIN,
    check_room_colors, check_room_rain, room_actions,
)

FRAME_COUNT = 620
SCENERY = ("room-window-open-sky", "room-window-coastal-horizon")
CUPS = ("room-cup-default", "room-cup-purchased")
SLOTS = ("room-first-points", "room-purchases", "room-cup-layout", "room-window-selection")
ACTION = "room-toggle-daylight"
DRY_SWITCHES = (394, 418)
# Projection of the purchased cup from the fixed Room camera at 1280 x 720.
CUP_REGION = np.s_[505:560, 587:636]


def verify_binding(project):
    level = read_json(project.parent / "assets/room.azurelevel")
    lights = [light for light in level["lights"] if light["id"] == "room-daylight"]
    assert len(lights) == 1, "Room must bind a single daylight emitter"
    light, = lights
    assert level["renderSettings"]["sceneLighting"] and light["shape"]["type"] == "directional"
    node, = (node for node in level["nodes"] if node["id"] == light["nodeId"])
    assert node["components"]["azure.script"]["data"]["asset"] == "assets:/room-daylight.lua"
    keys = read_json(project)["runtime"]["input"]
    key, = keys[ACTION]
    assert [name for name, codes in keys.items() if key in codes] == [ACTION]


def replay_actions(project, destination):
    room_actions(project, destination)
    replay = read_json(destination)
    binding = read_json(project)["runtime"]["input"]
    for action, frames in (("room-cycle-window-view", (6,)), (ACTION, (52, 82, *DRY_SWITCHES))):
        key, = binding[action]
        for frame in frames:
            replay["actions"].extend({"frame": frame + offset, "action": "key", "key": key,
                                      "down": offset == 0} for offset in (0, 1))
    replay["actions"].sort(key=lambda entry: entry["frame"])
    write(destination, replay)
    return len(replay["actions"])


def save_inputs(profile):
    return {slot: next(profile.glob(f"project-*/save-{slot}.json")) for slot in SLOTS}


def check_cold_profile(trace, profile, seeds):
    poses = [json.loads(line)["nodes"] for line in trace.read_bytes().splitlines()]
    scenes = [next(scene for scene in SCENERY if scene in nodes) for nodes in poses]
    assert [scene for scene, _ in groupby(scenes)] == [SCENERY[1], SCENERY[0], SCENERY[1]]
    assert all(CUPS[0] not in nodes and CUPS[1] in nodes for nodes in poses)
    bounds = poses[0][CUPS[1]]["worldBounds"]
    assert all(nodes[CUPS[1]]["worldBounds"] == bounds for nodes in poses)
    restored = {slot: digest(path) for slot, path in save_inputs(profile).items()}
    assert restored == seeds, restored
    return {"restoredSaveSHA256": restored, "cupBounds": bounds, "initialScenery": scenes[0]}


def check_daylight(captures, delay):
    samples = [DRY_SWITCHES[0] - 4, DRY_SWITCHES[0] + 7, DRY_SWITCHES[1] + 7]
    frames = [frame + delay for frame in samples]

    def rgb(frame):
        with Image.open(captures[frame - 1]) as image:
            assert image.size == CAPTURE_SIZE, image.size
            return np.asarray(image.convert("RGB"), dtype=np.int16)

    morning, dusk, restored = (rgb(frame) for frame in frames)
    cup_delta = np.max(np.abs(morning[CUP_REGION] - dusk[CUP_REGION]), axis=-1)
    cup_reset = int(np.max(np.abs(morning[CUP_REGION] - restored[CUP_REGION])))
    pane_delta = max(int(np.max(np.abs(morning[PANE_ROOM] - frame[PANE_ROOM]))) for frame in (dusk, restored))
    changed = int(np.count_nonzero(cup_delta >= 6))
    assert changed >= 100 and cup_reset <= 1 and pane_delta <= 1, (changed, cup_reset, pane_delta)
    return {"frames": frames, "cupPixelsChangedBySixCodes": changed, "cupMaxCodeDifference": int(cup_delta.max()),
            "cupMorningReturnMaxCodeDifference": cup_reset, "coastPaneMaxCodeDifference": pane_delta,
            "frameSHA256": {str(frame): digest(captures[frame - 1]) for frame in frames}}


def run(player, project, resources, output, cache_seed, save_seed):
    verify_binding(project)
    output.mkdir()
    staged, sources = stage(project, output / "room")
    profile = output / "profile"
    inputs = save_inputs(save_seed)
    seeds = {slot: digest(path) for slot, path in inputs.items()}
    for path in inputs.values():
        destination = profile / path.relative_to(save_seed)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, destination)

    cache = staged.parent / ".azure/cache/vulkan" / cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(cache_seed, cache)
    seed_hash = digest(cache_seed)
    runtime, replay, request, trace, images = (output / name for name in
        ("runtime.json", "actions.json", "pose-request.json", "pose-frames.jsonl", "frames"))
    action_count = replay_actions(project, replay)
    nodes = [SASH, "room-window-frame", *SCENERY, *CUPS]
    write(request, {"frameLimit": FRAME_COUNT, "nodes": [
        *({"id": key} for key in nodes), {"id": RAIN, "joints": DROP_JOINTS},
    ]})
    command = [player, "--project", staged, "--resource-root", resources, "--save-root", profile,
               "--runtime-report", runtime, "--game-actions", replay, "--capture-dir", images,
               "--capture-frames", str(FRAME_COUNT), "--capture-fps", "60",
               "--width", str(CAPTURE_SIZE[0]), "--height", str(CAPTURE_SIZE[1]),
               "--qa-camera", "scene", "--qa-light", "scene"]
    write(output / "command.json", [str(value) for value in command])
    env = dict(os.environ, PATH=str(resources) + os.pathsep + os.environ["PATH"],
               AZURERENDER_RESOURCE_ROOT=str(resources), AZURE_RENDER_POSE_TRACE=str(request))
    log = output / "player.log"
    with log.open("wb") as console:
        subprocess.run(command, env=env, cwd=output, stdout=console, stderr=subprocess.STDOUT, timeout=110, check=True)
    console = log.read_text(encoding="utf-8", errors="replace")
    assert f"Rendered frames: {FRAME_COUNT}" in console and "Allocator after unload: buffers=0 images=0" in console
    assert not re.search(r"VUID-|Validation Error|\[error\]", console)
    loaded = re.search(r"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+)", console)
    assert loaded and int(loaded[1]) == cache_seed.stat().st_size - 52
    assert digest(cache_seed) == seed_hash and all(digest(path) == seeds[slot] for slot, path in inputs.items())
    assert all(digest(path) == sha for path, sha in sources.items())

    report = read_json(runtime)
    assert report["replayedActions"] == action_count
    room_views = {(tuple(row["camera"]), tuple(row["target"])) for row in report["routeFrames"]
                  if row["levelReference"] == "assets:/room.azurelevel"}
    assert len(room_views) == 1, room_views
    cues = verify_cues(report, frame_count=FRAME_COUNT, offsets=GESTURES)
    timing, frames_by_clip, rain = check_room_rain(report, trace)
    captures = sorted(images.glob("frame_*.png"))
    colors = check_room_colors(captures, timing, frames_by_clip, cues["cues"], frame_count=FRAME_COUNT)
    result = {"daylight": check_daylight(captures, report["replayDelayedFrames"]),
              "coldProfile": check_cold_profile(trace, profile, seeds),
              "weather": {**timing, **rain, **colors}, "cues": cues,
              "renderedFrames": FRAME_COUNT, "cameraPose": list(room_views)[0],
              "replayedActions": action_count, "cleanAllocatorExit": True, "playerSHA256": digest(player),
              "cacheSeedSHA256": seed_hash, "cacheProfile": f"{int(loaded[2]):x}",
              "reportSHA256": digest(runtime), "poseTraceSHA256": digest(trace), "actionsSHA256": digest(replay)}
    write(output / "source-inputs.json", {str(path): sha for path, sha in sources.items()})
    write(output / "verification.json", result)
    print(json.dumps({"daylight": result["daylight"], "renderedFrames": FRAME_COUNT,
                      "cleanAllocatorExit": True}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "project", "resources", "output", "cache-seed", "save-seed"):
        parser.add_argument("--" + arg, type=lambda value: Path(value).resolve(), required=True)
    run(**vars(parser.parse_args()))
