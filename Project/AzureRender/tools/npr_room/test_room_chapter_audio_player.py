"""Match the production room's chapter callbacks with the mounted animation tracks."""

import argparse
import json
from pathlib import Path

from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_batch_joint_room_player import play_case
from tools.npr_room.test_joined_room_player import physical_client_pixels, snapshot
from tools.npr_room.test_mainline_timer_player import save_report, slot
from tools.npr_room.test_room_toolbar_player import BUTTON_COLORS, TOOLBAR_REGION, cold, control_pixels, validate_layout
from test_notes_player import playing


OBSERVER = '''
local chapterEvents343 = {}
room_source_event_observer = function(event, outcome)
    chapterEvents343[#chapterEvents343 + 1] = {event[1], event[#event - 3], event[#event - 2],
                                             event[#event - 1], event[#event], outcome}
    assert(self:try_write_save("room-chapter-callbacks", {1, chapterEvents343}))
end
'''


def dispatched(profile, slot_name):
    record = slot(profile, slot_name)
    return record[1] if record else []


def chapter_report(result, events, tracks, nodes):
    outcomes = []
    for method, state, clock, cue_time, clip, outcome in events:
        authored = [event for event in tracks.get(clip, [])
                    if event["name"] == method and abs(event["seconds"] - cue_time) < 1e-5]
        assert authored, (method, state, clip, cue_time)
        if method in nodes or "Clothes" in method or "Chair" in method:
            outcomes.append(dict(method=method, state=state, clip=clip, cueTime=cue_time,
                                 animationClock=clock, outcome=outcome, mountedAudio=nodes.get(method),
                                 sourceGuids=sorted({event["source"] for event in authored})))
    result["sourceCallbacks"] = outcomes
    result["dispatchedCallbackCount"] = len(events)
    result["audibleCallbackNodes"] = sorted({entry[1] for entry in result["callbacks"]})
    result["queuedWithoutPlaybackEvidence"] = sorted({event["mountedAudio"] or event["method"] for event in outcomes
        if event["outcome"] == "audio-start-queued" and event["mountedAudio"] not in result["audibleCallbackNodes"]})
    return result


def verify(directory, attempt, groups):
    player = directory / "runtime/bin/AzurePlayer.exe"
    resources = directory / "resources"
    project = directory / "room/project.azureproject"
    assets = project.parent / "assets"
    script = assets / "pomodoro.lua"
    profile = directory / "profile"
    output = directory / attempt
    prior = snapshot(profile)
    assert len(prior["room-unlocks"][1]) == 33
    chapters = json.loads((directory / "chapters.json").read_bytes())["chapters"]
    level = json.loads((assets / "room.azurelevel").read_bytes())
    prefix = "room-source-cue-"
    nodes = {node["id"].removeprefix(prefix): node["id"] for node in level["nodes"] if node["id"].startswith(prefix)}
    nodes["PlayChairCreaking"] = nodes["ChairCreak"]
    graph = json.loads((assets / "heroine/humanoid-source-events.json").read_bytes())
    tracks = {item["clip"]: item["events"] for item in graph["eventTracks"]}
    slot_name = f"room-chapter-callbacks-{attempt}"
    buffer = script.read_bytes()
    assert script.stat().st_nlink == 1 and b"local room_source_event_observer, room_source_events" in buffer
    script.write_bytes(buffer + OBSERVER.replace('"room-chapter-callbacks"', json.dumps(slot_name)).encode())
    observer_sha = digest(script)
    session, results = {}, []

    def ready(window, call):
        session["call"] = call
        validate_layout(call, window, (1920, 1080), player, project, output)
        assert snapshot(profile) == prior

    try:
        with physical_client_pixels(), playing(player, project, resources, profile, output, on_ready=ready,
                player_args=("--width", "1920", "--height", "1080", "--fixed-frame-step", "--capture-fps", "12"),
                exit_target="room-exit-confirm") as (click, press, _, capture):
            page = 0
            call = session["call"]
            ordinary = control_pixels(capture("toolbar-before-story.png"), TOOLBAR_REGION, BUTTON_COLORS)
            assert ordinary > 100
            for index in groups:
                chapter = chapters[index - 1]
                group = chapter["group"]
                offset = len(dispatched(profile, slot_name))
                case = (index, chapter, set(nodes.values()))
                locked = []

                def locked_toolbar():
                    count = control_pixels(capture(f"{group}-toolbar-locked.png"), TOOLBAR_REGION, BUTTON_COLORS)
                    assert count < ordinary / 10, (group, ordinary, count)
                    locked.append(count)

                page, result = play_case(call, click, press, capture, profile, project, case, page, group,
                                         complete=True, on_started=locked_toolbar, extent=(1920, 1080))
                report = chapter_report(result, dispatched(profile, slot_name)[offset:], tracks, nodes)
                report["toolbarPixels"] = [ordinary, *locked]
                if group == "main_01":
                    assert nodes["RubbingClothes2"] in report["audibleCallbackNodes"], report
                save_report(output / f"{group}.json", report)
                results.append(report)
            click("room-exit-open")
        assert snapshot(profile) == prior
    finally:
        script.write_bytes(buffer)
    save_report(output / "clean-exit.json", {"observerSHA256": observer_sha, "preservedSlots": sorted(prior)})
    after = cold(player, project, resources, profile, directory / f"{attempt}-cold")
    save_report(directory / f"{attempt}.json", {"replay": results, "cleanExit": True, "cold": after,
                "observerSHA256": observer_sha, "roomScriptSHA256": digest(script)})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--managed", type=Path, required=True)
    parser.add_argument("--attempt", default="chapter-audio")
    parser.add_argument("--entry", nargs="+", type=int, choices=(2, 24, 33), default=(2, 24, 33))
    args = parser.parse_args()
    assert args.attempt == Path(args.attempt).name and args.attempt not in (".", "..")
    verify(args.managed.resolve(), args.attempt, args.entry)
