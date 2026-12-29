"""Replay a registered Room sky catalog in an isolated Player project."""

import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy
from tools.npr_room.test_room_layer_restart import LEVELS


def stage(source, output, seed):
    with room_copy(source.parent, output) as project:
        cache = source.parent / ".azure/cache"
        for path in cache.glob("*/*.azcache"):
            target = project / ".azure/cache" / path.relative_to(cache)
            target.parent.mkdir(parents=True, exist_ok=True)
            os.link(path, target)
        pipeline = project / ".azure/cache/vulkan" / seed.name
        pipeline.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(seed, pipeline)
    return output / source.name


def replay(args, project, catalog, output, profile, *, steps, frames):
    output.mkdir()
    scene = json.loads((project.parent / "assets/room.azurelevel").read_bytes())
    nodes = {node["id"] for node in scene["nodes"]}
    selected = {node for group in catalog.values() for node in group}
    assert selected <= nodes and sum(map(len, catalog.values())) == len(selected) and all(catalog.values())
    key, = json.loads(project.read_bytes())["runtime"]["input"][args.action]
    actions = [{"frame": 0, "action": "wait-level", "reference": LEVELS[-1],
                "afterRevision": 0, "timeoutFrames": 300},
               {"frame": 1, "action": "focus", "focused": True}]
    for index in range(steps):
        frame = (index + 1) * 16
        actions.extend({"frame": frame + delay, "action": "key", "key": key, "down": pressed}
                       for delay, pressed in ((0, True), (1, False)))
    route, report, request = (output / name for name in ("actions.json", "runtime.json", "pose.json"))
    write(route, {"schemaVersion": 1, "actions": actions})
    write(request, {"frameLimit": frames, "nodes": [{"id": node} for node in sorted(selected)]})
    command = [args.player, "--project", project, "--resource-root", args.resources,
               "--save-root", profile, "--runtime-report", report, "--game-actions", route,
               "--fixed-frame-step", "--smoke-frames", str(frames), "--width", "640", "--height", "360",
               "--qa-camera", "scene", "--qa-light", "scene"]
    write(output / "command.json", list(map(str, command)))
    environment = dict(os.environ, PATH=str(args.resources) + os.pathsep + os.environ["PATH"],
                       AZURERENDER_RESOURCE_ROOT=str(args.engine_resources or args.resources),
                       AZURE_RENDER_POSE_TRACE=str(request))
    log = output / "player.log"
    with log.open("wb") as console:
        subprocess.run(command, cwd=output, env=environment, stdout=console, stderr=subprocess.STDOUT,
                       check=True, timeout=110)
    return verify_recording(catalog, output)


def verify_recording(catalog, output):
    log_text = (output / "player.log").read_text(encoding="utf-8", errors="replace")
    report = output / "runtime.json"
    actions = json.loads((output / "actions.json").read_bytes())["actions"]
    selected = {node for group in catalog.values() for node in group}
    assert re.search(r"Allocator after unload: buffers=0 images=0", log_text)
    assert not re.search(r"VUID-|SYNC-HAZARD|Validation Error|\[error\]", log_text)
    state = json.loads(report.read_bytes())
    rows = state["routeFrames"]
    assert tuple(dict.fromkeys(row["levelReference"] for row in rows)) == LEVELS
    assert state["scene"] == "room" and state["replayedActions"] == len(actions)
    assert not state["scriptErrors"] and not state["presentationErrors"]
    assert all(not any(row[key] for key in ("loadError", "scriptErrors", "presentationErrors")) for row in rows)
    trace = output / "pose-frames.jsonl"
    counts = Counter()
    sequence = []
    for line in trace.read_bytes().splitlines():
        row = json.loads(line)
        visible = [phase for phase, ids in catalog.items() if row["nodes"].keys() & set(ids)]
        assert len(visible) == 1, (row["frame"], visible)
        phase, = visible
        counts[phase] += 1
        if not sequence or phase != sequence[-1]:
            sequence.append(phase)
    assert all(count >= 3 for count in counts.values()), counts
    visible_at_exit = {node["id"] for node in state["nodes"] if node["visible"]}
    assert visible_at_exit & selected == set(catalog[sequence[-1]])
    return {"sequence": sequence, "drawFramesBySky": counts, "frames": len(rows),
            "replayDelayedFrames": state["replayDelayedFrames"], "cleanAllocatorExit": True,
            "runtimeSHA256": digest(report), "poseTraceSHA256": digest(trace)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("project", "bindings", "player", "resources", "cache-seed", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--engine-resources", type=Path)
    parser.add_argument("--action", default="window-time-switch")
    parser.add_argument("--save-slot", default="room-sky")
    parser.add_argument("--phase", action="append", required=True)
    args = parser.parse_args()
    for name in ("project", "bindings", "player", "resources", "cache_seed", "engine_resources"):
        path = getattr(args, name)
        if path is not None:
            setattr(args, name, path.resolve(strict=True))
    args.output = args.output.resolve()
    if args.project.name != "project.azureproject" or args.output.is_relative_to(args.project.parent):
        parser.error("Use project.azureproject and a new output outside its project directory")
    args.output.mkdir()
    bindings = json.loads(args.bindings.read_bytes())["slots"]
    assert set(args.phase) == bindings.keys() and len(args.phase) == len(bindings) >= 2
    assert len(bindings) <= 10
    before = {path: digest(path) for path in (args.project, args.bindings, args.cache_seed,
              *sorted((args.project.parent / "assets").rglob("*"))) if path.is_file()}
    project = stage(args.project, args.output / "room", args.cache_seed)
    profile = args.output / "profile"
    cycle = args.phase + args.phase[:2]
    switches = len(cycle) - 1
    played = replay(args, project, bindings, args.output / "cycle", profile, steps=switches, frames=220 + 16 * switches)
    record_result(args, project, bindings, cycle, played, before)


def record_result(args, project, bindings, cycle, played, before):
    assert played["sequence"] == cycle, played
    profile = args.output / "profile"
    save, = profile.glob(f"project-*/save-{args.save_slot}.json")
    saved = digest(save)
    saved_slot = json.loads(save.read_bytes())
    assert saved_slot["schemaVersion"] == 1 and saved_slot["payload"] == [1, cycle[-1]]
    restored = replay(args, project, bindings, args.output / "cold", profile, steps=0, frames=220)
    assert restored["sequence"] == cycle[-1:] and saved == digest(save), restored
    assert all(digest(path) == sha for path, sha in before.items())
    write(args.output / "source-inputs.json", {str(path): sha for path, sha in before.items()})
    result = {"cycle": played, "cold": restored, "saveSHA256": saved, "bindingsSHA256": before[args.bindings],
              "projectSHA256": before[args.project], "playerSHA256": digest(args.player)}
    write(args.output / "verification.json", result)
    print(json.dumps(result))


if __name__ == "__main__":
    main()
