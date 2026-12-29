"""Replay spontaneous rest speech and its saved filter in ordinary Player processes."""
import argparse
import json
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.reference_inventory import digest
from test_birthday_story_player import until
from test_idle_face_player import payload
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def verify(player, resources, room, inventory, output):
    output.mkdir()
    project = room / "project.azureproject"
    profile = output / "profile"
    meta = json.loads((room / "self-talk-receipt.json").read_bytes())
    assert meta["storySHA256"] == digest(inventory)
    story = json.loads(inventory.read_bytes())
    bank = {Path(row["asset"]).name: (name, row) for name, rows in meta["groups"].items() for row in rows}
    clicks = json.loads((room / "voice-receipt.json").read_bytes())["responses"]
    assert len(bank) == 61
    manual = {Path(row["asset"]).name for row in clicks}
    slot = "room-self-talk"
    folder = output / "ordinary"
    with playing(player, project, resources, profile, folder) as (click, _, _, screenshot):
        start = time.monotonic()
        until(lambda: opened_voice(folder), meta["timing"]["max"] + 30, "No spontaneous original speech")
        elapsed = time.monotonic() - start
        selected, = opened_voice(folder)
        name, row = bank[selected]
        screenshot("spontaneous.png")
        click("self-talk-filter")
        assert payload(profile, slot) == [1, False]
    folder = output / "filtered"
    with playing(player, project, resources, profile, folder) as (click, _, _, _):
        assert payload(profile, slot) == [1, False]
        time.sleep(meta["timing"]["max"] + 5)
        assert not opened_voice(folder), opened_voice(folder)
        click("room-voice-talk")
        until(lambda: opened_voice(folder), 12, "Missing manual reply with filter enabled")
        reply, = opened_voice(folder)
        assert reply in manual
        click("self-talk-filter")
        assert payload(profile, slot) == [1, True]
    save(profile, project, slot, [2, False, "future"])
    saved, = profile.glob("project-*/save-room-self-talk.json")
    prior = saved.read_bytes()
    with playing(player, project, resources, profile, output / "protected") as (click, _, _, _):
        click("self-talk-filter")
    assert saved.read_bytes() == prior
    position, = story["commandsByGroup"][row["group"]]
    observed = dict(group=row["group"], row=position, audioGuid=row["audioGuid"],
                    sourceSHA256=digest(room / "assets" / row["asset"]))
    result = dict(sourceInventorySHA256=meta["storySHA256"], playerSHA256=digest(player),
                  controllerSHA256=digest(room / "assets/pomodoro.lua"), assemblySHA256=digest(room / "self-talk-receipt.json"),
                  naturalBank=name, observed=[dict(run="ordinary", groups=[observed])],
                  elapsedAfterReadySeconds=elapsed, filteredSeconds=meta["timing"]["max"]+5,
                  manualWithFilter=reply, protectedSaveSHA256=digest(saved),
                  frameSHA256=digest(output / "ordinary/spontaneous.png"), processes=3)
    (output / "verification.json").write_text(json.dumps(result, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("player", "resources", "room", "inventory", "output"):
        parser.add_argument("--"+field, type=Path, required=True)
    verify(**vars(parser.parse_args()))
