"""Replay three authored chapters using the formal log and collect native clip evidence."""

import argparse
import json
from pathlib import Path
import time

from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_mainline_timer_player import PREFIX, save_report, slot
from tools.npr_room.test_joined_room_player import start_scene_order
from tools.npr_room.verify_native_mainline import cold_track
from test_notes_player import playing
from test_story_player import opened_voice, wait_for_choice


CASES = (
    ("main_14", 15, 1, (201,)),
    ("main_29", 30, None, (3, 1200, 1202)),
    ("main_32", 33, 1, (1500, 1504)),
)


def track_clip(call, frames, trace):
    state = json.loads(call("query", name="game.state"))
    assert not state["scriptErrors"] and not state["presentationErrors"] and not state["loadError"], state
    body, = (node for node in state["animations"] if node["node"] == "heroine-body")
    frames.update(state["frame"], body)
    trace.append((state["frame"], body["clip"], body["time"], body["previousClip"], body["blend"]))


class ClipPositions:
    def __init__(self):
        self.spans = {}

    def update(self, frame, body):
        span = self.spans.setdefault(body["clip"], {"firstFrame": frame, "lastFrame": frame, "time": []})
        span["lastFrame"] = frame
        span["time"].append(body["time"])

    def receipt(self):
        return {clip: {"firstFrame": span["firstFrame"], "lastFrame": span["lastFrame"],
                       "time": [min(span["time"]), max(span["time"])]}
                for clip, span in self.spans.items()}


def replay(room, resources, player, profile, chapters, output, cases, accelerated=False):
    phase = output / "player"
    prior = slot(profile, "room-unlocks")
    calendar = slot(profile, "work-calendar")
    assert len(prior[1]) == 33
    api, presentation, results = {}, 0, []
    player_args = ("--set", "runtime.maxFrameRate=60")
    if accelerated:
        player_args += ("--fixed-frame-step", "--capture-fps", "20")
    with playing(player, room, resources, profile, phase,
                 on_ready=lambda window, call: api.update(call=call, pid=window.pid),
                 player_args=player_args) as (click, press, _, screenshot):
        assert len(start_scene_order(room, phase)) == 5
        call = api["call"]
        for group, entry, choice, required in cases:
            chapter = chapters[entry - 1]
            assert chapter["group"] == group
            voices = {Path(command["asset"]).name: command["row"]
                      for command in chapter["commands"] if command.get("audioGuid")}
            previous_voices = len(opened_voice(phase))
            last_voice = max(voices, key=voices.get)
            last_line, = (row for row in chapter["commands"] if row["row"] == voices[last_voice])
            poses, trace, chosen = ClipPositions(), [], False
            screens = {}
            click(PREFIX + "log", wait=8)
            page = (entry - 1) // 6
            for _ in range(page - presentation):
                click(PREFIX + "log-next", wait=5)
            presentation = page
            click(PREFIX + f"replay-{entry}", wait=5)
            if choice is not None:
                def observe_choice(filename):
                    track_clip(call, poses, trace)
                    return screenshot(filename)

                wait_for_choice(observe_choice, room.parent, choice, 55, group + "-choice")
                click(PREFIX + f"option-{choice}")
                chosen = True
            deadline = time.monotonic() + 150
            last_voice_at = None
            while time.monotonic() < deadline:
                track_clip(call, poses, trace)
                clip = trace[-1][1]
                if clip in required and clip not in screens:
                    screens[clip] = digest(screenshot(f"{group}-clip-{clip}.png"))
                decoded = [name for name in opened_voice(phase)[previous_voices:] if name in voices]
                if decoded and decoded[-1] == last_voice and last_voice_at is None:
                    last_voice_at = time.monotonic()
                tail = last_line["frames"] / last_line["sampleRate"] + last_line["hold"]
                if last_voice_at is not None and time.monotonic() - last_voice_at >= tail and clip == 0:
                    click("notes-toggle", wait=8)
                    click("note-text", wait=8)
                    press(269)  # A native keyboard event requires the ordinary note field to have focus.
                    click("notes-toggle")
                    track_clip(call, poses, trace)
                    break
                time.sleep(.08)
            else:
                raise AssertionError(f"{group} replay did not return to Room")
            actual = poses.receipt()
            replay_result = {"group": group, "voiceRows": [voices[name] for name in decoded], "observedClips": actual,
                             "sourceClipsRequired": sorted(required), "poseFrameCount": len(trace), "screensSHA256": screens,
                             "observedAdvancingRequired": sorted(clip for clip in required if clip in actual
                                and actual[clip]["time"][1] > actual[clip]["time"][0]),
                             "clearedToIdle": trace[-1][1] == 0, "ordinaryRoomInputRestored": True,
                             "originalChoice": choice if chosen else None}
            assert slot(profile, "room-unlocks") == prior and slot(profile, "work-calendar") == calendar
            save_report(output / f"{group}-pose-replay.json", {"summary": replay_result, "frames": trace})
            results.append(replay_result)
    return {"pid": api["pid"], "chapters": results, "cleanExit": True, "accelerated": accelerated}


def run(directory, output, chosen, cold, accelerated):
    player = directory / "runtime/bin/AzurePlayer.exe"
    resources = directory / "resources"
    room = directory / "room/project.azureproject"
    profile = directory / "profile"
    chapters = json.loads((directory / "chapters.json").read_bytes())["chapters"]
    mapping = json.loads((room.parent / "formal-story-motion-receipt.json").read_bytes())["sourceReferences"]
    sessions = []
    cases = []
    for group, entry, choice, motions in CASES:
        if group not in chosen:
            continue
        required = set()
        for number in motions:
            state, = mapping[str(number)]["identifiedStates"]
            required.add(state["clipIndex"])
        cases.append((group, entry, choice, required))
    if cases:
        phase = output / "chapters-native"
        phase.mkdir()
        sessions.append(replay(room, resources, player, profile, chapters, phase, cases, accelerated))
    if cold:
        cold_track(player, room, resources, profile, output / "cold")
    save_report(output / "formal-story-motion-replay.json", {
        "playerSHA256": digest(player), "replays": sessions,
        "coldSHA256": digest(output / "cold" / "verification.json") if cold else None,
    })
    for result in sessions:
        for row in result["chapters"]:
            assert row["clearedToIdle"] and row["ordinaryRoomInputRestored"], row
            if not result["accelerated"]:
                assert row["sourceClipsRequired"] == row["observedAdvancingRequired"], row


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--managed", type=Path, required=True)
    groups = [case[0] for case in CASES]
    parser.add_argument("--chapter", nargs="*", choices=groups, default=groups)
    parser.add_argument("--no-cold", action="store_true")
    parser.add_argument("--accelerated", action="store_true")
    parser.add_argument("--evidence-dir")
    args = parser.parse_args()
    directory = args.managed.resolve()
    evidence = directory if args.evidence_dir is None else directory / args.evidence_dir
    if evidence != directory:
        if evidence.resolve().parent != directory:
            parser.error("Evidence directory must be a direct child of the managed run")
        evidence.mkdir()
    run(directory, evidence, set(args.chapter), not args.no_cold, args.accelerated)
