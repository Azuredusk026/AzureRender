"""Replay the dated birthday reaction, interrupted and completed, in the ordinary room."""
import argparse
from datetime import date
import json
from pathlib import Path
import time

from reference_inventory import digest
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def until(test, seconds, message):
    deadline = time.monotonic() + seconds
    while not test():
        assert time.monotonic() < deadline, message
        time.sleep(.15)


def verify(player, resources, room, output):
    receipt = json.loads((room / "birthday-story-receipt.json").read_bytes())
    group, clips = receipt["group"], receipt["clips"]
    expected = [Path(row["asset"]).name for row in clips]
    assert all(digest(room / "assets" / clip["asset"]) == clip["sha256"] for clip in clips)
    project = room / "project.azureproject"
    output.mkdir()
    profile = output / "profile"
    baseline = [1, ["tutorial_01", "main_01"], [], []]
    save(profile, project, "room-unlocks", baseline)
    history, = profile.glob("project-*/save-room-unlocks.json")
    def played(): return json.loads(history.read_bytes())["payload"]
    first = output / "interrupted"
    with playing(player, project, resources, profile, first) as (click, _, type_text, screenshot):
        today = date.today()
        click("birthday-open")
        click("birthday-first")
        type_text(str(today.month))
        click("birthday-second")
        type_text(str(today.day))
        click("birthday-review", wait=3)
        click("birthday-ack")
        click("birthday-submit")
        click("room-voice-talk")
        until(lambda: opened_voice(first), 12, "First birthday voice did not start")
        assert opened_voice(first) == expected[:1], opened_voice(first)
        screenshot("birthday.png")
    assert played() == baseline
    second = output / "completed"
    connection, samples = {}, set()
    def ready(_, call): connection["call"] = call
    def complete():
        state = json.loads(connection["call"]("query", name="game.state"))
        assert not state["scriptErrors"] and not state["presentationErrors"]
        actors = [item for item in state["animations"] if item["node"].startswith("heroine-")]
        assert len(actors) == 7 and len({(item["clip"], item["time"]) for item in actors}) == 1
        samples.add(actors[0]["clip"])
        return group in played()[1]
    with playing(player, project, resources, profile, second, on_ready=ready) as (click, _, _, _):
        click("room-voice-talk")
        until(complete, 150, "Birthday conversation did not reach its completion save")
    assert opened_voice(second) == expected, opened_voice(second)
    assert played() == [1, [*baseline[1], group], [], []]
    graph = json.loads((room / "assets/heroine/humanoid-motion.json").read_bytes())
    names = {"story-Base001", "story-Motion3_Start_PressHands", "story-Base001_Motion12_Start_Nod"}
    required = {item["clip"] for item in graph["states"] if item["name"] in names}
    assert len(required) == 3 and required <= samples, (required, samples)
    saved = history.read_bytes()
    final = output / "reopened"
    with playing(player, project, resources, profile, final) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(final), 12, "Ordinary room reply did not start")
        normal, = opened_voice(final)
        idle = json.loads((room / "voice-receipt.json").read_bytes())["responses"]
        assert normal in {Path(row["asset"]).name for row in idle}
    assert history.read_bytes() == saved
    report = dict(group=group, sourceInventorySHA256=receipt["storySHA256"], rows=[r["row"] for r in clips],
                  audioSHA256=[r["sha256"] for r in clips], playerSHA256=digest(player),
                  controllerSHA256=digest(room / "assets/pomodoro.lua"), savedSHA256=digest(history),
                  interruptedAfter=clips[0]["row"], frameSHA256=digest(first / "birthday.png"),
                  synchronizedParts=7, observedClips=sorted(samples), ordinaryAfterCompletion=normal, processes=3)
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    verify(**vars(cli.parse_args()))
