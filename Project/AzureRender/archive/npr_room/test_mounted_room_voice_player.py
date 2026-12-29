"""Replay two voiced tutorial routes from a mounted Room, including cold reopen."""

import argparse
import json
from pathlib import Path
import shutil
import sys
import time

from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import process_image, query_state, write_json
from test_notes_player import playing
from test_story_player import (
    PREFIX, assert_locked, compare_voices, normal_room_fixture, opened_voice, slot, wait_for_slot,
)


TUTORIAL_ROWS = (9, 24, 30, 39, 44, 45, 46, 48, 57, 59, 62, 64, 67, 69, 72, 73, 74, 75, 76)


def confirm_media(registered, mounted, chapters):
    receipt_name = "opening-dialogue-receipt.json"
    receipt = json.loads((registered / receipt_name).read_bytes())
    assert receipt["sourceSHA256"] == digest(chapters)
    assert digest(registered / receipt_name) == digest(mounted / receipt_name)
    story = json.loads(chapters.read_bytes())["chapters"]
    proof = {}
    for chapter in story:
        lines = [row for row in chapter["commands"] if row.get("asset")]
        for row in lines:
            assert row["frames"] > 0 and row["sampleRate"] > 0, row["row"]
            expected = receipt["voiceSHA256"][row["asset"]]
            assert digest(registered / "assets" / row["asset"]) == expected
            assert digest(mounted / "assets" / row["asset"]) == expected
        proof[chapter["group"]] = {"voices": len(lines),
                                  "declaredSeconds": sum(row["frames"] / row["sampleRate"] for row in lines)}
    assert sum(row["voices"] for row in proof.values()) == len(receipt["voiceSHA256"]) == 33
    return proof


def finish_tutorial(click, choice):
    click(PREFIX + "option-1", wait=70)
    click(PREFIX + "heroine", wait=38)
    for option in (1, 2, 3, 4, choice):
        click(PREFIX + f"option-{option}", wait=45)
    click(PREFIX + "log", wait=35)
    click(PREFIX + "log")
    click("notes-toggle", wait=8)
    click("notes-toggle")


def replay(player, room, registered, resources, chapters, inventory, warm_cache, output, resume_cold=False):
    mounted = output / "room"
    if not resume_cold:
        output.mkdir()
        with room_copy(room, mounted):
            pass
        cache = mounted / ".azure/cache/vulkan" / warm_cache.name
        cache.parent.mkdir(parents=True)
        shutil.copyfile(warm_cache, cache)
    proof = confirm_media(registered, mounted, chapters)
    profile = output / "profile"
    controls = {}
    pids = []
    options = ("--fixed-frame-step", "--capture-fps", "12", "--set", "runtime.maxFrameRate=60")

    def ready(window, call):
        assert process_image(window.pid).samefile(player)
        controls["call"] = call
        pids.append(window.pid)

    with normal_room_fixture(mounted, chapters, inventory) as (project, level, authored, _):
        first_line, = (row for chapter in authored for row in chapter["commands"] if row["row"] == 96)
        initial = output / "initial"
        if resume_cold:
            assert "Allocator after unload: buffers=0 images=0" in (initial / "stdout.log").read_text(encoding="utf-8")
        else:
            with playing(player, project, resources, profile, initial, level_reference=level,
                         on_ready=ready, player_args=options) as (click, *_):
                click(PREFIX + "start")
                finish_tutorial(click, 1)
                assert slot(profile, "room-unlocks")[1] == ["tutorial_01"]
                assert_locked(click)
        compare_voices(initial, authored, [*TUTORIAL_ROWS, 80, 85, 86])
        ledger, = profile.glob("project-*/save-room-unlocks.json")
        initial_hash, initial_time = digest(ledger), ledger.stat().st_mtime_ns

        cold = output / ("cold-resume" if resume_cold else "cold")
        with playing(player, project, resources, profile, cold, level_reference=level,
                     on_ready=ready, player_args=options) as (click, *_):
            assert slot(profile, "room-unlocks")[1] == ["tutorial_01"]
            assert_locked(click)
            click(PREFIX + "log", wait=8)
            click(PREFIX + "replay-1", wait=8)
            finish_tutorial(click, 2)
            assert (digest(ledger), ledger.stat().st_mtime_ns) == (initial_hash, initial_time)
            click("timer-mode-button")
            click("timer-toggle-button")
            call = controls["call"]
            time.sleep(1.35)
            click("timer-end-button")
            progress = wait_for_slot(profile, "work-calendar", lambda value: value[0] == 2 and value[2][0] == 2, 12)
            before = query_state(call)["audioStarts"]
            click(PREFIX + "start", wait=10)
            deadline = time.monotonic() + 15
            while Path(first_line["asset"]).name not in opened_voice(cold):
                assert time.monotonic() < deadline, "First unlocked chapter did not open its voice"
                time.sleep(.1)
            assert query_state(call)["audioStarts"] > before
        compare_voices(cold, authored, [*TUTORIAL_ROWS, 83, 85, 86, 96])
        assert (digest(ledger), ledger.stat().st_mtime_ns) == (initial_hash, initial_time)
    assert len(set(pids)) == len(pids) == (1 if resume_cold else 2)
    result = {"programSHA256": digest(player), "voiceInventory": proof, "tutorialVoicedRowsEach": 22,
              "selectedVoiceRows": [80, 83], "replayPreservedLedger": True, "unlockedLevel": progress[2][0],
              "firstChapterVoiceRow": 96, "simulationFramesPerSecond": 12, "cleanExits": 2, "returnedToNotes": True}
    write_json(output / "verification.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    names = ("player", "room", "registered", "resources", "chapters", "inventory", "warm-cache", "output")
    for name in names:
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--resume-cold", action="store_true")
    args = parser.parse_args()
    paths = (getattr(args, name.replace("-", "_")).resolve() for name in names)
    print(json.dumps(replay(*paths, resume_cold=args.resume_cold)))
