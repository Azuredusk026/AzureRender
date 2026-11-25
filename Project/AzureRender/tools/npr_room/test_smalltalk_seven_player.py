"""Replay the seventh small talk after the cat-headphone episode in a regular room."""
import argparse
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from test_birthday_story_player import until
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_story_player import slot
from test_unlock_room_player import save


def verify(player, resources, room, output):
    receipt = json.loads((room / "smalltalk-seven-receipt.json").read_bytes())
    group = receipt["group"]
    expected = [Path(line["asset"]).name for line in receipt["clips"]]
    for line in receipt["clips"]:
        assert digest(room / "assets" / line["asset"]) == line["sha256"]
    output.mkdir()
    project = output / "room/project.azureproject"
    assets = project.parent / "assets"
    shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
    shutil.copyfile(room / project.name, project)
    script = assets / "pomodoro.lua"
    original = script.read_text(encoding="utf-8")
    anchor = "function() return translate(opening_tags) end, setHeroineState)"
    assert original.count(anchor) == 1
    script.write_text(original.replace(anchor, anchor[:-1] + ", function(n) return n or .04 end)"),
                      encoding="utf-8", newline="\n")
    profile = output / "profile"
    seen = ["tutorial_01", *[f"main_{n:02}" for n in range(1, 10)], "smalltalk_01"]
    history = [1, seen, [], []]
    save(profile, project, "room-unlocks", history)
    locked = output / "locked"
    with playing(player, project, resources, profile, locked) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(locked), 20, "Missing eligible earlier talk")
        assert opened_voice(locked)[0] not in expected
    assert slot(profile, "room-unlocks") == history
    seen.append(receipt["prerequisite"])
    save(profile, project, "room-unlocks", history)
    interrupted = output / "interrupted"
    with playing(player, project, resources, profile, interrupted) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(interrupted), 20, "Missing first line")
        assert opened_voice(interrupted) == expected[:1]
    assert slot(profile, "room-unlocks") == history
    awards = slot(profile, "room-achievements")
    complete = output / "complete"
    sequence = []
    graph = json.loads((assets / "heroine/humanoid-motion.json").read_bytes())
    clips = {state["name"]: state["clip"] for state in graph["states"]}
    wanted = [clips[key] for key in ("story-Base001", "story-Motion3_Start_PressHands",
                                      "story-Base001_Motion3_PressHands", "story-Motion3_End_PressHands",
                                      "story-Base001")]
    connection = {}

    def ready(_, call):
        connection["call"] = call

    def completed():
        state = json.loads(connection["call"]("query", name="game.state"))
        actors = [a for a in state["animations"] if a["node"].startswith("heroine-")]
        assert len(actors) == 7 and len({(a["clip"], a["time"]) for a in actors}) == 1
        if not sequence or sequence[-1] != actors[0]["clip"]:
            sequence.append(actors[0]["clip"])
        return group in slot(profile, "room-unlocks")[1]

    with playing(player, project, resources, profile, complete, on_ready=ready) as (click, _, _, shot):
        click("room-voice-talk")
        until(lambda: opened_voice(complete), 20, "First line did not open")
        assert opened_voice(complete) == expected[:1]
        assert not completed()
        shot("first-line.png")
        until(completed, 160, "Seventh talk did not finish")
        assert opened_voice(complete) == expected
        assert sequence == wanted, (sequence, wanted)
    finished = [1, [*seen, group], [], []]
    assert slot(profile, "room-unlocks") == finished
    assert slot(profile, "room-achievements") == awards
    reopened = output / "reopened"
    with playing(player, project, resources, profile, reopened) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(reopened), 20, "Missing previously seen seventh talk")
        assert opened_voice(reopened) == expected[:1]
    assert slot(profile, "room-unlocks") == finished
    result = dict(group=group, rows=receipt["rows"], sourceInventorySHA256=receipt["storySHA256"],
                  audioSHA256=[line["sha256"] for line in receipt["clips"]], prerequisite=receipt["prerequisite"],
                  sourceThresholds=receipt["thresholds"], testDrawPercent=4, processes=4, seenReopened=True,
                  synchronizedParts=7, observedAnimationClips=sequence, playerSHA256=digest(player),
                  controllerSHA256=digest(room / "assets/pomodoro.lua"), fixtureControllerSHA256=digest(script),
                  frameSHA256=digest(complete / "first-line.png"))
    (output / "verification.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    verify(**{name: path.resolve() for name, path in vars(cli.parse_args()).items()})
