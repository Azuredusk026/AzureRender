"""Exercise the unlocked heatstroke talk and its one-time result in normal Player processes."""
import argparse
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.room_geometry import copy_room_asset
from reference_inventory import digest
from test_birthday_story_player import until
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def payload(profile, slot):
    files = list(profile.glob(f"project-*/save-{slot}.json"))
    return json.loads(files[0].read_bytes())["payload"] if files else None


def verify(player, resources, room, output):
    output.mkdir()
    receipt = json.loads((room / "smalltalk-receipt.json").read_bytes())
    group, award = receipt["group"], "SMALL_TALK_HEATSTROKE"
    expected = [Path(row["asset"]).name for row in receipt["clips"]]
    assert len(expected) == 6 and all(digest(room / "assets" / row["asset"]) == row["sha256"] for row in receipt["clips"])
    target, profile = output / "room", output / "profile"
    shutil.copytree(room / "assets", target / "assets", copy_function=copy_room_asset,
                    ignore=shutil.ignore_patterns(".azure"))
    project = target / "project.azureproject"
    shutil.copyfile(room / project.name, project)
    script = target / "assets/pomodoro.lua"
    program = script.read_text(encoding="utf-8")
    anchor = "function() return translate(opening_tags) end, setHeroineState)"
    assert program.count(anchor) == 1
    script.write_text(program.replace(anchor, anchor[:-1] + ", function(n) return n and 1 or .04 end)"),
                      encoding="utf-8", newline="\n")
    baseline = [1, ["tutorial_01", "main_01"], [], []]
    locked = output / "locked"
    with playing(player, project, resources, profile, locked) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(locked), 12, "Missing ordinary response while chapter one is locked")
        idle = json.loads((room / "voice-receipt.json").read_bytes())["responses"]
        ordinary = {Path(row["asset"]).name for row in idle}
        assert opened_voice(locked)[0] in ordinary
    save(profile, project, "room-unlocks", baseline)
    first = output / "interrupted"
    with playing(player, project, resources, profile, first) as (click, _, _, screenshot):
        click("room-voice-talk")
        until(lambda: opened_voice(first), 12, "Missing first small talk line")
        assert opened_voice(first) == expected[:1]
        screenshot("tea.png")
    assert payload(profile, "room-unlocks") == baseline
    assert award not in (payload(profile, "room-achievements") or [1, []])[1]
    second = output / "completed"
    samples, connection = set(), {}
    def ready(_, call): connection["call"] = call
    def completed():
        state = json.loads(connection["call"]("query", name="game.state"))
        assert not state["scriptErrors"] and not state["presentationErrors"]
        parts = [item for item in state["animations"] if item["node"].startswith("heroine-")]
        assert len(parts) == 7 and len({(part["clip"], part["time"]) for part in parts}) == 1
        samples.add(parts[0]["clip"])
        return group in payload(profile, "room-unlocks")[1]
    with playing(player, project, resources, profile, second, on_ready=ready) as (click, _, _, _):
        click("room-voice-talk")
        until(completed, 165, "Missing small talk completion")
        assert opened_voice(second) == expected
        click("room-voice-talk", wait=4)
        until(lambda: len(opened_voice(second)) > len(expected), 12, "Missing ordinary reply after small talk")
        assert opened_voice(second)[-1] in ordinary
    assert payload(profile, "room-unlocks") == [1, [*baseline[1], group], [], []]
    awards = payload(profile, "room-achievements")
    assert awards[1].count(award) == 1
    graph = json.loads((room / "assets/heroine/humanoid-motion.json").read_bytes())
    names = {"story-BreakBase004", "story-Base001", "story-Motion1_Start_FrustrationRight", "story-Base001_Motion12_Start_Nod"}
    required = {entry["clip"] for entry in graph["states"] if entry["name"] in names}
    assert len(required) == 4 and required <= samples, (required, samples)
    final = output / "seen"
    with playing(player, project, resources, profile, final) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(final), 12, "The previously seen talk did not pass its four-percent draw")
        assert opened_voice(final) == expected[:1]
    assert payload(profile, "room-achievements") == awards
    for run in (locked, first, second, final):
        log = (run / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log
    report = dict(group=group, rows=[r["row"] for r in receipt["clips"]], audioSHA256=[r["sha256"] for r in receipt["clips"]],
                  sourceInventorySHA256=receipt["storySHA256"], playerSHA256=digest(player), award=award,
                  poseIndex=receipt["clipIndex"], poseFrames=receipt["frames"], intervalSeconds=receipt["intervalSeconds"],
                  nativePoseSHA256=receipt["sampleSHA256"], observedAnimationClips=sorted(samples), synchronizedParts=7,
                  productionControllerSHA256=digest(room / "assets/pomodoro.lua"), fixtureControllerSHA256=digest(script),
                  drawPercent=4, lockedReturnedOrdinary=True, interruptedAt=receipt["clips"][0]["row"], seenReopened=True,
                  teaFrameSHA256=digest(first / "tea.png"), processes=4)
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    verify(**vars(cli.parse_args()))
