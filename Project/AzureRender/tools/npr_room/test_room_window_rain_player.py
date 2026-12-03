"""Check the live RoomScene window weather in the standalone Player."""

import argparse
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
from tools.npr_room.test_room_layer_restart import LEVELS, SASH, clip_edges, stage, verify_cues
from tools.npr_room.test_notes_player import playing
from tools.npr_room.window_rain import FADE_SECONDS, PERIOD, RAIN, SPEED, WEATHER_INPUT

# Fixed room camera: the left pane and its central mullion are clear of the moving chair.
PANE = np.s_[21:175, 275:590]
MULLION = np.s_[20:115, 601:627]


def inspect_frames(path, window_node):
    rows = [json.loads(line)["nodes"] for line in path.read_text(encoding="utf-8").splitlines()]
    presence = [(visible, sum(1 for _ in span)) for visible, span in groupby(RAIN in row for row in rows)]
    assert [visible for visible, _ in presence] == [False, True, False], presence
    active = [row for row in rows if RAIN in row]
    depth = min(row[RAIN]["worldBounds"]["min"][0] - row[window_node]["worldBounds"]["max"][0]
                for row in active)
    assert depth > .01, depth
    samples = [[joint["world"][13] for joint in row[RAIN]["joints"]] for row in active]
    steps = [current - prior for before, after in zip(samples, samples[1:])
             for prior, current in zip(before, after, strict=True)]
    falling = [step for step in steps if -.06 < step < -.0005]
    assert len(falling) >= 20 and len(falling) > len(steps) * .60, steps
    vertical_step = median(falling)
    assert -.025 < vertical_step < -.008, vertical_step
    return dict(visibility=presence, minimumDepthBehindFrame=depth, medianVerticalStep=vertical_step,
                descendingSamples=len(falling))


def compare(captures):
    colors = []
    for path in captures:
        with Image.open(path) as item:
            assert item.size == (1280, 720), item.size
            colors.append(np.asarray(item.convert("RGB"), dtype=np.int16))
    clear, first, second, restored = (color[PANE] for color in colors)

    def changed(left, right):
        return np.max(np.abs(left - right), axis=-1) > 6

    after_clear = changed(clear, restored)
    wet = [int(np.count_nonzero(changed(clear, sample) & ~after_clear)) for sample in (first, second)]
    motion = int(np.count_nonzero(changed(first, second) & ~after_clear))
    dry = int(np.count_nonzero(after_clear))
    assert min(wet) >= 120 and motion >= 80, (wet, motion, dry)
    assert dry <= max(30, int(min(wet) * .20)), (wet, dry)
    mullion = [int(np.count_nonzero(changed(colors[0][MULLION], color[MULLION]))) for color in colors[1:]]
    assert mullion == [0, 0, 0], mullion
    return dict(wetPixels=wet, movingPixels=motion, dryReturnChangedPixels=dry, mullionChangedPixels=mullion)


def replay(player, project, resources, output, window_node):
    descriptor = read_json(project)
    bindings = descriptor["runtime"]["input"]
    assert WEATHER_INPUT in bindings, "The project has no room rainfall control"
    key, = bindings[WEATHER_INPUT]
    output.mkdir(exist_ok=False)
    request = output / "pose-request.json"
    write(request, dict(frameLimit=1800, nodes=[dict(id=window_node), dict(id=RAIN, joints=list(range(8)))]))
    environment = "AZURE_RENDER_POSE_TRACE"
    previous = os.environ.get(environment)
    os.environ[environment] = str(request)
    channel = None

    def ready(window, call):
        nonlocal channel
        channel = call
        call("input", domain="game", event={"action": "focus", "focused": True})

    try:
        with playing(player, project, resources, output / "profile", output / "native",
                     level_reference="inspection:/room.azurelevel", on_ready=ready,
                     player_args=("--fixed-frame-step",)) as (_, press, _, shot):
            dry = shot("weather-clear.png")
            press(key, domain="game")
            channel("wait-frames", frames=22)
            first = shot("weather-rain-first.png")
            channel("wait-frames", frames=9)
            second = shot("weather-rain-second.png")
            press(key, domain="game")
            channel("wait-frames", frames=22)
            restored = shot("weather-restored.png")
    finally:
        if previous is None:
            del os.environ[environment]
        else:
            os.environ[environment] = previous

    proof = inspect_frames(output / "pose-frames.jsonl", window_node)
    proof.update(compare((dry, first, second, restored)))
    write(output / "verification.json", proof)
    print(json.dumps(proof))


FRAME_COUNT = 560
CAPTURE_SIZE = (1280, 720)
GESTURES = (114, 174, 234)
RAIN_ON, COAST, RAIN_OFF = 14, 166, 356
PANE_ROOM = np.s_[195:485, 270:570]
FOREGROUND_ROOM = np.s_[55:108, 260:615]
FRAME_ROOM = np.s_[180:256, 214:226]
DROP_JOINTS = list(range(8))


def room_actions(project, output):
    binding = read_json(project)["runtime"]["input"]
    startup = read_json(project.parent / "tests/room-window-replay.json")["actions"][:6]
    actions = [(RAIN_ON, WEATHER_INPUT), (GESTURES[0], "room-open-window"),
               (COAST, "room-cycle-window-view"), (GESTURES[1], "room-open-window"),
               (GESTURES[2], "room-open-window"), (RAIN_OFF, WEATHER_INPUT)]
    for frame, action in actions:
        key, = binding[action]
        startup.extend({"frame": frame + offset, "action": "key", "key": key, "down": offset == 0}
                       for offset in (0, 1))
    write(output, {"schemaVersion": 1, "actions": startup})
    return len(startup)


def check_room_rain(report, trace):
    room = [row for row in report["routeFrames"] if row["levelReference"] == LEVELS[-1]]
    poses = [json.loads(line)["nodes"] for line in trace.read_bytes().splitlines()]
    assert len(room) == len(poses), (len(room), len(poses))
    sky, coast = "room-window-open-sky", "room-window-coastal-horizon"
    timing = {}
    rain_frames = []
    matched = []
    for route, nodes in zip(room, poses, strict=True):
        frame = route["frame"]
        state = {animation["node"]: animation for animation in route["animations"]}
        rain = state[RAIN]
        clip = rain["clip"]
        assert state[SASH]["clip"] == nodes[SASH]["animation"]["clip"]
        assert (sky in nodes) != (coast in nodes), frame
        if coast in nodes and "fadeIn" in timing and "coast" not in timing:
            timing["coast"] = frame
        if clip == 2 and "fadeIn" not in timing:
            timing["fadeIn"] = frame
        if clip == 4 and "fadeOut" not in timing:
            timing["fadeOut"] = frame
        if RAIN in nodes:
            rain_frames.append(frame)
            assert abs(nodes[RAIN]["animation"]["seconds"] - rain["time"]) < 1e-6
            joints = nodes[RAIN]["joints"]
            assert [joint["index"] for joint in joints] == DROP_JOINTS
            depth = (nodes[RAIN]["worldBounds"]["min"][0] - nodes["room-window-frame"]["worldBounds"]["max"][0])
            assert depth > 0.01, depth
            matched.append((frame, clip, rain["time"], [joint["world"][13] for joint in joints]))
        elif clip != 1:
            raise AssertionError(f"Missing rain pose at frame {frame}, clip {clip}")
    edges = clip_edges(room, RAIN)
    assert [clip for _, clip in edges] == [1, 2, 3, 4, 1], edges
    terminal_steps = [edges[index + 1][0] - edges[index][0] + 1 for index in (1, 3)]
    assert terminal_steps == [round(FADE_SECONDS * 60)] * 2, terminal_steps
    assert rain_frames == list(range(rain_frames[0], rain_frames[-1] + 1))
    assert rain_frames[0] == timing["fadeIn"] and rain_frames[-1] < room[-1]["frame"]
    for label, request in (("fadeIn", RAIN_ON), ("coast", COAST), ("fadeOut", RAIN_OFF)):
        assert abs(timing[label] - request - report["replayDelayedFrames"]) <= 2, timing

    frames_by_clip = {clip: [(frame, time) for frame, observed, time, _ in matched if observed == clip]
                      for clip in (2, 3, 4)}
    assert all(abs(len(frames_by_clip[clip]) - FADE_SECONDS * 60) <= 1 for clip in (2, 4)), frames_by_clip
    decay = []
    boundaries = []
    tick = SPEED / 60
    for (last_frame, last_clip, _, prior), (frame, clip, _, current) in zip(matched, matched[1:]):
        assert frame == last_frame + 1
        step = median(b - a for a, b in zip(prior, current, strict=True))
        decay.append(step)
        if clip != last_clip or frame == timing["coast"]:
            boundaries.append({"frame": frame, "stepMetres": step})
            assert abs(step + tick) < .0008, (frame, step, tick)
    regular = [step for step in decay if abs(step + tick) < .0008]
    assert len(regular) >= .95 * len(decay), (len(regular), len(decay))
    assert len(boundaries) in (3, 4)
    return timing, frames_by_clip, {"rainTraceFrames": len(matched), "medianFallMetresPerFrame": median(regular),
                                    "regularFallSteps": len(regular), "fallAcrossBoundaries": boundaries,
                                    "fadeSampleFrames": [len(frames_by_clip[2]), len(frames_by_clip[4])],
                                    "fadeTerminalSteps": terminal_steps}


def check_room_colors(captures, timing, frames_by_clip, cues, *, frame_count=FRAME_COUNT):
    assert len(captures) == frame_count, len(captures)

    def rgb(frame):
        with Image.open(captures[frame - 1]) as png:
            assert png.size == CAPTURE_SIZE, png.size
            return np.asarray(png.convert("RGB"), dtype=np.int16)

    def linear(colors):
        encoded = colors / 255.
        return np.where(encoded <= .04045, encoded / 12.92, ((encoded + .055) / 1.055) ** 2.4)

    clear_sky_frame = timing["fadeIn"] - 4
    clear_coast_frame = timing["fadeOut"] + 24
    sky_dry, coast_dry = rgb(clear_sky_frame), rgb(clear_coast_frame)
    sky_baseline, coast_baseline = linear(sky_dry[PANE_ROOM]), linear(coast_dry[PANE_ROOM])
    wet_frames = {frame for frame, _ in frames_by_clip[3]}
    fall_period_frames = round(PERIOD * 60)
    measured_frames = []

    def samples(phase, baseline, ref_offset):
        groups = [[], [], []]
        sample_details = []
        limits = ((.11, .29), (.38, .62), (.71, .89))
        for frame, seconds in frames_by_clip[phase]:
            fraction = seconds / FADE_SECONDS
            group = next((index for index, (low, high) in enumerate(limits) if low <= fraction <= high), None)
            if group is None:
                continue
            reference = frame + ref_offset
            assert reference in wet_frames
            if phase == 2:
                assert reference < cues[0]["actor"]
            else:
                assert reference >= cues[-1]["actorIdle"]
            wet_delta = linear(rgb(reference)[PANE_ROOM]) - baseline
            fade_delta = linear(rgb(frame)[PANE_ROOM]) - baseline
            mask = np.max(np.abs(wet_delta), axis=-1) > .012
            coverage = int(np.count_nonzero(mask))
            assert coverage >= 24, (frame, reference, coverage)
            strength = float(np.sum(fade_delta[mask] * wet_delta[mask]) / np.sum(wet_delta[mask] ** 2))
            expected = fraction if phase == 2 else 1 - fraction
            assert abs(strength - expected) < .26, (frame, reference, strength, expected)
            groups[group].append(strength)
            measured_frames.extend((frame, reference))
            sample_details.append({"frame": frame, "wetReference": reference, "pixels": coverage,
                                   "ratio": strength, "expected": expected})
        return [median(group) for group in groups], sample_details

    fade_in, fade_in_details = samples(2, sky_baseline, fall_period_frames)
    fade_out, fade_out_details = samples(4, coast_baseline, -fall_period_frames)
    assert 0 < fade_in[0] < fade_in[1] < fade_in[2] < 1, fade_in
    assert 1 > fade_out[0] > fade_out[1] > fade_out[2] > 0, fade_out

    def changed(first, second):
        return int(np.count_nonzero(np.max(np.abs(first[PANE_ROOM] - second[PANE_ROOM]), axis=-1) > 6))

    wet_counts, moving_counts, dry_counts = [], [], []
    for dry, dry_neighbor, details in (
            (sky_dry, clear_sky_frame - 2, fade_in_details),
            (coast_dry, clear_coast_frame + 2, fade_out_details)):
        refs = [rgb(item["wetReference"]) for item in details]
        wet = min(changed(dry, image) for image in refs)
        moving = changed(refs[0], refs[-1])
        noise = changed(dry, rgb(dry_neighbor))
        assert wet >= 120 and moving >= 80 and noise <= max(30, int(wet * .20)), (wet, moving, noise)
        wet_counts.append(wet)
        moving_counts.append(moving)
        dry_counts.append(noise)
    switch_pair = [timing["coast"] - 3, timing["coast"] + 3]
    before, after = (rgb(frame) for frame in switch_pair)
    coast_change = float(np.mean(np.max(np.abs(linear(before[PANE_ROOM]) - linear(after[PANE_ROOM])), axis=-1)))
    assert coast_change > .015, coast_change

    selected = sorted({clear_sky_frame - 2, clear_sky_frame, *measured_frames,
                       *switch_pair, clear_coast_frame, clear_coast_frame + 2})
    wall = max(int(np.max(np.abs(rgb(frame)[FOREGROUND_ROOM] - sky_dry[FOREGROUND_ROOM]))) for frame in selected)
    frame_color = max(int(np.max(np.abs(rgb(frame)[FRAME_ROOM] - sky_dry[FRAME_ROOM]))) for frame in selected)
    assert wall <= 1 and frame_color <= 1, (wall, frame_color)
    return {"fadeInLinearRatio": fade_in, "fadeOutLinearRatio": fade_out,
            "matchedFadeInSamples": fade_in_details, "matchedFadeOutSamples": fade_out_details,
            "coastSwitchLinearPaneDifference": coast_change, "wetPixels": wet_counts,
            "movingPixels": moving_counts, "dryNoisePixels": dry_counts,
            "foregroundMaxCodeDifference": wall, "windowFrameMaxCodeDifference": frame_color,
            "checkedColorFrames": selected}


def replay_formal(player, source, resources, output, cache_seed):
    player, source, resources, output, cache_seed = (path.resolve() for path in
                                                      (player, source, resources, output, cache_seed))
    output.mkdir()
    project, hashes = stage(source, output / "room")
    replay, runtime, trace = (output / name for name in ("actions.json", "runtime.json", "pose-frames.jsonl"))
    expected_actions = room_actions(source, replay)
    request = output / "pose-request.json"
    nodes = [{"id": key} for key in (SASH, "room-window-frame", "room-window-open-sky", "room-window-coastal-horizon")]
    write(request, {"frameLimit": FRAME_COUNT, "nodes": [*nodes, {"id": RAIN, "joints": DROP_JOINTS}]})
    cache = project.parent / ".azure/cache/vulkan" / cache_seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(cache_seed, cache)
    seed_hash = digest(cache_seed)
    assert digest(cache) == seed_hash
    images = output / "frames"
    command = [player, "--project", project, "--resource-root", resources, "--save-root", output / "profile",
               "--runtime-report", runtime, "--game-actions", replay, "--capture-dir", images,
               "--capture-frames", str(FRAME_COUNT), "--capture-fps", "60",
               "--width", str(CAPTURE_SIZE[0]), "--height", str(CAPTURE_SIZE[1]),
               "--qa-camera", "scene", "--qa-light", "scene"]
    write(output / "command.json", [str(value) for value in command])
    env = dict(os.environ, PATH=str(resources) + os.pathsep + os.environ["PATH"],
               AZURERENDER_RESOURCE_ROOT=str(resources), AZURE_RENDER_POSE_TRACE=str(request))
    log = output / "player.log"
    with log.open("wb") as console:
        subprocess.run(command, env=env, cwd=output, stdout=console, stderr=subprocess.STDOUT, timeout=95, check=True)

    contents = log.read_text(encoding="utf-8", errors="replace")
    assert f"Rendered frames: {FRAME_COUNT}" in contents and "Allocator after unload: buffers=0 images=0" in contents
    assert not re.search(r"VUID-|Validation Error|\[error\]", contents)
    loaded = re.search(r"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+)", contents)
    assert loaded and int(loaded[1]) == cache_seed.stat().st_size - 52
    assert digest(cache_seed) == seed_hash
    assert all(digest(path) == sha for path, sha in hashes.items())
    write(output / "source-inputs.json", {str(path): sha for path, sha in hashes.items()})

    report = read_json(runtime)
    assert report["replayedActions"] == expected_actions
    route = report["routeFrames"]
    room_views = {(tuple(row["camera"]), tuple(row["target"])) for row in route if row["levelReference"] == LEVELS[-1]}
    assert len(room_views) == 1, room_views
    cue_proof = verify_cues(report, frame_count=FRAME_COUNT, offsets=GESTURES)
    timing, frames_by_clip, rain_proof = check_room_rain(report, trace)
    captures = sorted(images.glob("frame_*.png"))
    colors = check_room_colors(captures, timing, frames_by_clip, cue_proof["cues"])
    result = {**cue_proof, **timing, **rain_proof, **colors,
              "cameraPose": list(room_views)[0], "captureSize": CAPTURE_SIZE, "renderedFrames": FRAME_COUNT,
              "replayedActions": expected_actions, "cleanAllocatorExit": True, "playerSHA256": digest(player),
              "cacheSeedSHA256": seed_hash, "cacheAfterSHA256": digest(cache),
              "cacheProfile": f"{int(loaded[2]):x}", "runtimeReportSHA256": digest(runtime),
              "poseTraceSHA256": digest(trace), "actionsSHA256": digest(replay),
              "sampleFrameSHA256": {str(frame): digest(captures[frame - 1]) for frame in colors["checkedColorFrames"]}}
    write(output / "verification.json", result)
    print(json.dumps(result))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "project", "resources", "output"):
        parser.add_argument("--" + name, type=lambda value: Path(value).resolve(), required=True)
    parser.add_argument("--window-frame")
    parser.add_argument("--formal", action="store_true")
    parser.add_argument("--cache-seed", type=Path)
    args = parser.parse_args()
    if args.formal:
        if args.cache_seed is None:
            raise SystemExit("--formal requires --cache-seed")
        replay_formal(args.player, args.project, args.resources, args.output, args.cache_seed)
    else:
        if not args.window_frame:
            raise SystemExit("The inspection replay requires --window-frame")
        replay(args.player, args.project, args.resources, args.output, args.window_frame)
