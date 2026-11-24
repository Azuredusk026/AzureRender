"""Open completed room history with protected achievement data and recover both local awards."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import time

from reference_inventory import digest
from test_notes_player import playing
from test_unlock_room_player import save


def verify(player, resources, room, output):
    project = room / "project.azureproject"
    output.mkdir()
    profile = output / "profile"
    save(profile, project, "room-unlocks", [1, ["tutorial_01"], [], []])
    save(profile, project, "work-calendar", [2, [], [1, 0, 0], 0, True])
    save(profile, project, "room-achievements", [2, ["future"]])
    slot, = profile.glob("project-*/save-room-achievements.json")
    original = slot.read_bytes()
    expected = {"COMPLETE_POMODORO_COUNT", "COMPLETE_TUTORIAL_COUNT"}
    gate = {}
    def ready(_, call): gate["call"] = call
    with playing(player, project, resources, profile, output / "recover", on_ready=ready):
        gate["call"]("wait-frames", frames=90)
        assert slot.read_bytes() == original
        save(profile, project, "room-achievements", [1, []])
        until = time.monotonic() + 8
        while True:
            entries = json.loads(slot.read_bytes())["payload"]
            if entries[0] == 1 and set(entries[1]) == expected and len(entries[1]) == 2:
                break
            assert time.monotonic() < until, entries
            time.sleep(.1)
    saved = slot.read_bytes()
    with playing(player, project, resources, profile, output / "reopen"):
        assert slot.read_bytes() == saved
    assert slot.read_bytes() == saved
    report = dict(processes=2, playerSHA256=digest(player), controllerSHA256=digest(room / "assets/pomodoro.lua"),
                  categories=sorted(expected), protectedSHA256=sha256(original).hexdigest(), savedSHA256=digest(slot))
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    verify(**vars(cli.parse_args()))
