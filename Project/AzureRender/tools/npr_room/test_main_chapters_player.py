"""Exercise level-gated main-story chapters and the talk log in the normal room."""
import argparse
import json
from pathlib import Path
import time

from reference_inventory import digest
from test_notes_player import playing
from test_local_media_player import snapshot_bytes
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def payload(profile, slot):
    project, = profile.glob("project-*")
    return json.loads(snapshot_bytes(project / f"save-{slot}.json"))["payload"]


def await_value(read, predicate, seconds):
    end = time.monotonic() + seconds
    while True:
        value = read()
        if predicate(value):
            return value
        assert time.monotonic() < end, value
        time.sleep(.25)


def verify(player, resources, room, chapters, output):
    authored = json.loads(chapters.read_bytes())["chapters"]
    receipt = json.loads((room / "opening-story-room-receipt.json").read_bytes())
    assert digest(chapters) == receipt["chaptersSHA256"]
    project = room / "project.azureproject"
    assert json.loads(project.read_bytes())["startupScene"] == "assets:/boot.azurelevel"
    selected = authored[2:]
    assert [c["episode"] for c in selected] == list(range(2, 2 + len(selected)))
    output.mkdir()
    profile = output / "profile"
    completed = [c["group"] for c in authored[:2]]
    save(profile, project, "room-unlocks", [1, completed, [], []])
    # The fixture supplies pre-existing progress just below level 3.
    threshold = json.loads((room / "work-progression-receipt.json").read_bytes())["levelThresholds"][1]
    save(profile, project, "work-calendar", [2, [], [2, threshold - .1, 0], 0])
    # A seeded save has no writer yet. Prepare its lock before the first Player starts.
    for seeded in profile.glob("project-*/save-*.json"):
        seeded.with_name(f".{seeded.stem}.lock").touch(exist_ok=False)
    rows = {}
    for index, chapter in enumerate(selected):
        group = chapter["group"]
        folder = output / group
        if index:
            calendar = payload(profile, "work-calendar")
            calendar[2][0:2] = [chapter["unlockLevel"], 0]
            save(profile, project, "work-calendar", calendar)
        with playing(player, project, resources, profile, folder) as (click, _, _, _):
            if index == 0:
                try:
                    click("opening-story-start")
                except AssertionError as rejected:
                    assert rejected.args[0]["code"] == "InvalidRequest", rejected
                else:
                    raise AssertionError("Next chapter visible below its unlock level")
                click("timer-mode-button")
                click("timer-toggle-button")
                time.sleep(1.5)
                click("timer-end-button")
                await_value(lambda: payload(profile, "work-calendar"), lambda v: v[2][0] == 3, 15)
            click("opening-story-start", wait=12)
            completed.append(group)
            await_value(lambda: payload(profile, "room-unlocks"), lambda v: v[1] == completed, 210)
        lines = [r for r in chapter["commands"] if r.get("asset")]
        expected = [Path(r["asset"]).name for r in lines]
        actual = [name for name in opened_voice(folder) if name in set(expected)]
        assert actual == expected, (group, actual, expected)
        rows[group] = [r["row"] for r in lines]
    saved = payload(profile, "room-unlocks")
    last = selected[-1]
    first_clip = next(Path(r["asset"]).name for r in last["commands"] if r.get("asset"))
    with playing(player, project, resources, profile, output / "reopened") as (click, _, _, _):
        click("opening-story-log", wait=8)
        click("opening-story-replay-" + str(len(authored)), wait=8)
        await_value(lambda: opened_voice(output / "reopened"), lambda v: first_clip in v, 60)
    assert payload(profile, "room-unlocks") == saved
    report = dict(chaptersSHA256=digest(chapters), playerSHA256=digest(player), startsAt=receipt["startupScene"],
                  completed=saved[1], playedVoiceRows=rows, coldReplay=last["group"],
                  firstUnlockByCountup=True, laterLevelsFromFixture=True, roomScriptSHA256=receipt["scriptSHA256"])
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "resources", "room", "chapters", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    verify(**vars(cli.parse_args()))
