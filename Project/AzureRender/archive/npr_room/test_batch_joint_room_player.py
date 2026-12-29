import argparse
import json
import math
import os
import time
from pathlib import Path

from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_mainline_timer_player import PREFIX, save_report, slot
from tools.npr_room.test_joined_room_player import (
    KEYBOARD_LAYOUTS, physical_client_pixels, record_layout, snapshot, start_scene_order, verify_final_cold,
)
from test_notes_player import playing
from tools.npr_room.test_formal_story_motion_player import ClipPositions, track_clip
from test_story_player import wait_for_choice


def observation(profile):
    record = slot(profile, "joint-room-observation")
    assert record is not None and len(record) == 10
    return record


def room_state(call):
    deadline = time.monotonic() + 12
    while True:
        result = json.loads(call("query", name="game.state"))
        assert not result["scriptErrors"] and not result["presentationErrors"] and not result["loadError"], result
        if not result["loading"] and result["levelReference"] == "assets:/room.azurelevel":
            return result
        assert time.monotonic() < deadline, "The Room did not finish loading for the camera sample"
        time.sleep(.1)


def camera_checkpoint(call, probe, label):
    game = room_state(call)
    return {"label": label, "frame": game["frame"], "actorPosition": probe[2],
            "actorRotation": probe[3], "viewPosition": game["camera"], "viewTarget": game["target"]}


def play_case(call, click, press, capture, profile, room, case, page, run_name, *, complete, on_started=None,
              extent=(1280, 720)):
    index, chapter, callback_nodes = case
    voice_files = {Path(row["asset"]).name: row["row"] for row in chapter["commands"] if row.get("audioGuid")}
    active = len(observation(profile)[5])
    expected = {name: slot(profile, name) for name in ("room-unlocks", "work-calendar", "notes", "todo")}
    poses, frames = ClipPositions(), []
    click(PREFIX + "log", wait=8)
    next_page = (index - 1) // 6
    button = "log-next" if next_page > page else "log-previous"
    for _ in range(abs(next_page - page)):
        click(PREFIX + button, wait=5)
    click(PREFIX + f"replay-{index}", wait=7)
    if on_started is not None:
        on_started()

    if chapter["group"] == "main_32":
        def sample_choice(filename):
            track_clip(call, poses, frames)
            return capture(filename)

        wait_for_choice(sample_choice, room.parent, 1, 45, run_name + "-choice", extent=extent)
        click(PREFIX + "option-1", wait=3)

    last_voice_row = max(voice_files.values())
    deadline = time.monotonic() + (135 if complete else 35)
    while time.monotonic() < deadline:
        track_clip(call, poses, frames)
        seen = observation(profile)
        events = seen[5][active:]
        shown = [voice_files[Path(item[2]).name] for item in events
                 if item[1] == "story-voice" and Path(item[2]).name in voice_files and item[3] > 0]
        feedback = [item for item in events if item[1] in callback_nodes and item[3] > 0]
        if complete:
            end = shown and shown[-1] == last_voice_row and frames[-1][1] == 0 and seen[4] == "idle"
            if end and not seen[6] and not seen[9] and max(map(abs, seen[8])) < 1e-5:
                click("notes-toggle", wait=6)
                click("note-text", wait=6)
                press(269)
                click("notes-toggle")
                break
        elif shown and feedback:
            break
        time.sleep(.085)
    else:
        raise AssertionError((chapter["group"], shown, feedback, seen[4]))
    assert {name: slot(profile, name) for name in expected} == expected
    return next_page, {
        "chapter": chapter["group"], "voiceRows": shown, "callbacks": feedback,
        "returnedToOrdinaryInput": complete, "animationClips": poses.receipt(),
        "camera": camera_checkpoint(call, observation(profile), run_name),
        "frameSHA256": digest(capture(run_name + "-sample.png")),
    }

def angular_distance(a, b):
    return math.sqrt(sum(((end - start + 180) % 360 - 180) ** 2
                         for start, end in zip(a, b, strict=True)))


def camera_delta(first, second):
    return {
        "actorMetres": math.dist(first["actorPosition"], second["actorPosition"]),
        "actorDegrees": angular_distance(first["actorRotation"], second["actorRotation"]),
        "viewMetres": math.dist(first["viewPosition"], second["viewPosition"]),
        "targetMetres": math.dist(first["viewTarget"], second["viewTarget"]),
    }


def compare_camera_returns(checkpoints):
    before, first_ending, representative, second_ending = checkpoints
    return {
        "initialToFirstEnding": camera_delta(before, first_ending),
        "firstEndingToRepresentative": camera_delta(first_ending, representative),
        "firstToSecondEnding": camera_delta(first_ending, second_ending),
    }


def seat_probe(directory, outer, extent):
    phase = directory / f"pose-{extent[1]}"
    phase.mkdir()
    request = phase / "pose-request.json"
    socks = outer["soleVertices"]
    nodes = [
        {"id": "heroine-body"},
        {"id": "heroine-bottom", "vertices": [335, 340, 149, 550]},
        {"id": "heroine-socks", "vertices": [index for values in socks.values() for index in values]},
    ]
    save_report(request, {"frameLimit": 600, "nodes": nodes})
    return request


def seated_sample(request, sole_groups):
    trace = request.with_name("pose-frames.jsonl")
    captured = trace.read_bytes()
    complete, separator, _ = captured.rpartition(b"\n")
    assert separator, f"No complete native pose frames in {request}"
    lines = complete.splitlines()
    candidates = []
    for line in lines:
        frame = json.loads(line)
        nodes = frame["nodes"]
        if {"heroine-body", "heroine-bottom", "heroine-socks"} <= nodes.keys():
            animation = nodes["heroine-body"]["animation"]
            if animation["clip"] == 0:
                candidates.append((abs(animation["seconds"] - .3667), frame))
    assert candidates, f"No seated body was drawn in {request}"
    _, frame = min(candidates, key=lambda row: row[0])
    nodes = frame["nodes"]
    sole = {vertex["index"]: vertex["world"] for vertex in nodes["heroine-socks"]["vertices"]}
    return {
        "frame": frame["frame"],
        "clip": nodes["heroine-body"]["animation"]["clip"],
        "clipSeconds": nodes["heroine-body"]["animation"]["seconds"],
        "soleLowestWorldY": {label: min(sole[index][1] for index in points) for label, points in sole_groups.items()},
        "lowerClothingWorldVertices": nodes["heroine-bottom"]["vertices"],
        "completeTraceBytes": len(complete) + 1,
        "rawTraceName": trace.name,
    }


def replay_from_verified_ui(player, project, resources, profile, phase, extent, core, story_probe, report):
    ready = {}
    previous = snapshot(profile)

    def on_ready(window, call):
        ready.update(call=call, pid=window.pid)
        framebuffer = json.loads(call("query", name="render.sampling"))["outputExtent"]
        assert window.extent() == framebuffer == list(extent)
        assert snapshot(profile) == previous
        assert start_scene_order(project, phase) == ["boot", "asset-load", "entry", "transition", "room"]

    options = ("--width", str(extent[0]), "--height", str(extent[1]),
               "--set", "runtime.maxFrameRate=60", "--fixed-frame-step", "--capture-fps", "12")
    with physical_client_pixels(), playing(player, project, resources, profile, phase, on_ready=on_ready,
                                          player_args=options) as (click, press, _, capture):
        report["checks"]["chapterReplay"] = {"status": "running"}
        result = story_probe(ready["call"], click, press, capture)
    assert snapshot(profile) == previous
    report.update(cleanExit=True, pid=ready["pid"], framebuffer=list(extent),
                  coldSaveMatched=True, earlierUiReceiptSHA256=digest(core),
                  fixedGameFramesPerSecond=12)
    report["checks"]["chapterReplay"] = {"status": "passed", "result": result}


def verify(directory, heights, attempt, cold, reuse_ui):
    player = directory / "runtime/bin/AzurePlayer.exe"
    project = directory / "room/project.azureproject"
    resources = directory / "resources"
    profile = directory / "profile"
    chapters = json.loads((directory / "chapters.json").read_bytes())["chapters"]
    sole = json.loads((directory / "seated-input.json").read_bytes())
    feedback = json.loads((directory / "joint-callback-input.json").read_bytes())
    nodes = set(feedback["audioNodes"])
    selected_callbacks = {
        "main_01": set(node for node in nodes if "RubbingClothes2" in node),
        "main_23": set(node for node in nodes if "ChairCreak" in node or "RubbingClothes2" in node),
        "main_29": set(node for node in nodes if "RubbingClothes3" in node),
        "main_32": set(node for node in nodes if "RubbingClothes2" in node or "ChairCreak" in node),
    }
    assert all(selected_callbacks.values()), selected_callbacks

    results = []
    for index, extent in enumerate(KEYBOARD_LAYOUTS):
        if extent[1] not in heights:
            continue
        phase = directory / f"{attempt}-{extent[0]}x{extent[1]}"
        request = seat_probe(phase.parent / f"{attempt}-traces", sole, extent)
        report = {
            "extent": list(extent),
            "checks": {name: {"status": "pending"} for name in (
                "startupAndLoadedAnimators", "environment", "notesAndTasks", "timingAndCalendar",
                "earnedMusic", "chapterReplay",
            )},
        }
        core = None
        if reuse_ui is not None:
            core = directory / f"{reuse_ui}-layout-{extent[1]}.json"
            original = json.loads(core.read_bytes())
            for name, check in original["checks"].items():
                if name != "chapterReplay":
                    assert check["status"] == "passed", (extent, name)
                    report["checks"][name] = check

        def story_probe(call, click, press, capture):
            seat = seated_sample(request, sole["soleVertices"])
            seat["roomSHA256"] = digest(capture("seated-before-story.png"))
            save_report(phase / "seated-observation.json", seat)
            if index == 0:
                records = []
                page = 0
                before = camera_checkpoint(call, observation(profile), "room-before")
                for tag, entry in (("ending-first", 33), ("representative", 2), ("ending-second", 33)):
                    chapter = chapters[entry - 1]
                    case = (entry, chapter, selected_callbacks[chapter["group"]])
                    page, result = play_case(call, click, press, capture, profile, project, case, page, tag, complete=True)
                    records.append(result)
                    save_report(phase / f"{tag}.json", result)
                assert all(record["callbacks"] for record in records), records
                drift = compare_camera_returns([before, *(record["camera"] for record in records)])
                assert all(delta["actorMetres"] < .0001 and delta["viewMetres"] < .0001
                           and delta["actorDegrees"] < .0001 and delta["targetMetres"] < .0001
                           for name, delta in drift.items() if name != "initialToFirstEnding"), drift
                return {"seated": seat, "replays": records, "cameraBefore": before, "cameraDelta": drift}
            entry = (2, 24)[index - 1]
            chapter = chapters[entry - 1]
            _, result = play_case(call, click, press, capture, profile, project,
                                  (entry, chapter, selected_callbacks[chapter["group"]]), 0, "callback", complete=False)
            return {"seated": seat, "representativeAudio": result}

        previous = os.environ.get("AZURE_RENDER_POSE_TRACE")
        os.environ["AZURE_RENDER_POSE_TRACE"] = str(request)
        try:
            if index == 0:
                pacing, countup = (), 300
            else:
                pacing, countup = ("--fixed-frame-step", "--capture-fps", "10"), 65
            if core is not None:
                replay_from_verified_ui(player, project, resources, profile, phase, extent, core, story_probe, report)
            else:
                record_layout(player, project, resources, profile, chapters, phase, extent, index, snapshot(profile),
                              report, story_probe=story_probe, pacing=pacing, countup_frames=countup,
                              activity_label=f"Joint {extent[0]}x{extent[1]} {attempt}")
        except (AssertionError, KeyError, OSError, RuntimeError, ValueError) as error:
            report.update(cleanExit=False, failure=str(error))
            for item in report["checks"].values():
                if item["status"] == "pending":
                    item["status"] = "not-run"
                elif item["status"] == "running":
                    item.update(status="failed", reason=str(error))
        finally:
            if previous is None:
                del os.environ["AZURE_RENDER_POSE_TRACE"]
            else:
                os.environ["AZURE_RENDER_POSE_TRACE"] = previous
        save_report(directory / f"{attempt}-layout-{extent[1]}.json", report)
        results.append(report)
    final = {}
    if cold and all(report["cleanExit"] for report in results):
        final = verify_final_cold(player, project, resources, profile, directory / f"{attempt}-cold", snapshot(profile))
    save_report(directory / f"{attempt}-joint-result.json", {"programSHA256": digest(player),
                "layouts": results, "finalCold": final})
    assert all(report["cleanExit"] for report in results), [report.get("failure") for report in results]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Verify native Room 339 UI and real story audio.")
    parser.add_argument("--managed", type=Path, required=True)
    parser.add_argument("--height", nargs="+", choices=[720, 800, 1080], type=int, default=[720, 800, 1080])
    parser.add_argument("--attempt", default="formal")
    parser.add_argument("--no-cold", action="store_true")
    parser.add_argument("--reuse-ui")
    args = parser.parse_args()
    directory = args.managed.resolve()
    traces = directory / f"{args.attempt}-traces"
    if traces.resolve().parent != directory:
        parser.error("The attempt must be a single directory name")
    traces.mkdir()
    if args.reuse_ui and (directory / args.reuse_ui).resolve().parent != directory:
        parser.error("The previous attempt must be a simple name")
    verify(directory, set(args.height), args.attempt, not args.no_cold, args.reuse_ui)
