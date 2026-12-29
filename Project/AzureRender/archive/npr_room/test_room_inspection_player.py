"""Verify the room inspection action through the normal standalone Player."""

import argparse
import json
from itertools import groupby
import os
from pathlib import Path
import subprocess

from tools.bind_animation_actions import read_json as read
from tools.npr_room.pbr_materials import write

LEVELS = ("boot", "asset-load", "entry", "transition", "room")
CLOCK = "room-inspection-clock"
MARKER = "room-inspection-marker"
FIGURE = "room-study-figure"
PAUSE, RESUME = 20, 55
REQUESTS = (9, 25, 75, 130)
UNLOCKED_REQUESTS = (25, 75)
FRAME_LIMIT = 480


def changes(rows, node):
    states = [(row["frame"], next(clip["clip"] for clip in row["animations"] if clip["node"] == node))
              for row in rows]
    return [next(group) for _, group in groupby(states, key=lambda item: item[1])]



def check_pose_study(trace, origin, delay, cue_frame):
    samples = {}
    for row in trace:
        if FIGURE not in row["nodes"]:
            continue
        figure = row["nodes"][FIGURE]
        joint = {item["index"]: item["localRotation"] for item in figure["joints"]}
        samples[row["frame"] + origin] = (joint[3][1], joint[2][0], figure["animation"]["seconds"])
    paused, resumed = PAUSE + delay, RESUME + delay
    span = [samples[frame] for frame in range(paused + 2, resumed - 2)]
    assert paused + 2 <= cue_frame < resumed - 2, (paused, cue_frame, resumed)
    look, spine, time = zip(*span, strict=True)
    assert max(look) - min(look) <= 1e-6 and abs(look[0]) > .02
    assert max(spine) - min(spine) > .025, spine
    assert time[-1] - time[0] > .4, time
    before, after = samples[resumed - 2][0], samples[resumed + 8][0]
    assert .025 < abs(after - before) < .075, (before, after)
    assert abs(samples[resumed + 2][0] - before) < .026
    return dict(pausedFrames=len(span), lookSpan=max(look) - min(look),
                spineSpan=max(spine) - min(spine), baseAdvance=time[-1]-time[0],
                lookChangeAfterResume=abs(after-before), cueWhilePaused=cue_frame)


def replay(player, project, resources, output, chair, check_layers=False):
    descriptor = read(project)
    bindings = descriptor["runtime"]["input"]
    assert "room-inspection" in bindings and "room-window-readiness" in bindings, \
        "The RoomScene inspection action is missing from the project"
    inspect, = bindings["room-inspection"]
    window, = bindings["room-window-readiness"]
    if check_layers:
        assert "room-look-pause" in bindings, "The RoomScene pose study has no pause action"
        pause, = bindings["room-look-pause"]
    mount = descriptor["startupScene"].split(":/", 1)[0]
    refs = [f"{mount}:/{level}.azurelevel" for level in LEVELS]
    events = [dict(frame=frame, action="wait-level", reference=ref, afterRevision=frame, timeoutFrames=300)
              for frame, ref in enumerate(refs)]
    keys = [(frame, inspect) for frame in REQUESTS] + [(17, window), (120, window)]
    if check_layers:
        keys += [(PAUSE, pause), (RESUME, pause)]
    for frame, key in sorted(keys):
        events += [dict(frame=frame, action="key", key=key, down=True),
                   dict(frame=frame + 1, action="key", key=key, down=False)]
    output.mkdir(exist_ok=False)
    source, runtime = output / "input.json", output / "runtime.json"
    write(source, dict(schemaVersion=1, actions=events))
    pose_request = output / "pose-request.json"
    nodes = [dict(id=chair), dict(id=MARKER)]
    if check_layers:
        nodes.append(dict(id=FIGURE, joints=[2, 3]))
    write(pose_request, dict(frameLimit=FRAME_LIMIT, nodes=nodes))
    command = [player, "--project", project, "--resource-root", resources, "--save-root", output / "profile",
               "--runtime-report", runtime, "--game-actions", source, "--fixed-frame-step", "--smoke-frames",
               str(FRAME_LIMIT), "--width", "640", "--height", "360"]
    env = dict(os.environ, AZURE_RENDER_POSE_TRACE=str(pose_request))
    with (output / "player.log").open("wb") as log:
        subprocess.run(command, cwd=output, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=220, check=True)

    report = read(runtime)
    assert report["scene"] == "room" and report["levelRevision"] == 5, report["levelRevision"]
    assert len(events) == report["replayedActions"], report["replayedActions"]
    assert not report["scriptErrors"] and not report["presentationErrors"], (
        report["scriptErrors"], report["presentationErrors"])
    assert b"Allocator after unload: buffers=0 images=0" in (output / "player.log").read_bytes()
    visits = [ref for ref, _ in groupby(row["levelReference"] for row in report["routeFrames"])]
    assert visits == refs and all(not row["loadError"] for row in report["routeFrames"]), visits
    room = [row for row in report["routeFrames"] if row["levelReference"] == refs[-1]]
    room = [row for row in room if any(clip["node"] == CLOCK for clip in row["animations"])]

    clock, marker = changes(room, CLOCK), changes(room, MARKER)
    assert [clip for _, clip in clock] == [0, 1, 0, 1, 0], clock
    assert [clip for _, clip in marker] == [0, 1, 0, 1, 0], marker
    offset = report["replayDelayedFrames"]
    for index, requested in zip((1, 3), UNLOCKED_REQUESTS, strict=True):
        start = clock[index][0]
        assert abs(start - requested - offset) <= 2, (clock, offset)
        assert 4 <= marker[index][0] - start <= 7 and marker[index + 1][0] < clock[index + 1][0], (clock, marker)

    trace = [json.loads(row) for row in (output / "pose-frames.jsonl").read_text(encoding="utf-8").splitlines()]
    shown = [MARKER in row["nodes"] for row in trace]
    visibility = [(visible, sum(1 for _ in group)) for visible, group in groupby(shown)]
    assert [visible for visible, _ in visibility] == [False, True, False, True, False], visibility
    receipt = dict(visits=visits, replayedActions=len(events), delayedFrames=offset,
                   clockEdges=clock, markerEdges=marker, visibility=visibility,
                   blockedRequests=[value for value in REQUESTS if value not in UNLOCKED_REQUESTS])
    if check_layers:
        frame_origin = marker[1][0] - trace[shown.index(True)]["frame"]
        receipt["poseLayers"] = check_pose_study(trace, frame_origin, offset, marker[1][0])
    write(output / "verification.json", receipt)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("player", "project", "resources", "output"):
        parser.add_argument("--" + argument, type=lambda value: Path(value).resolve(), required=True)
    parser.add_argument("--chair", required=True)
    parser.add_argument("--check-layers", action="store_true")
    args = parser.parse_args()
    replay(args.player, args.project, args.resources, args.output, args.chair, args.check_layers)
