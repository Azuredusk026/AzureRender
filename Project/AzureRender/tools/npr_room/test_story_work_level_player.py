"""Exercise story-dependent work settlement and a cold restart in the normal room."""
import argparse
import json
from pathlib import Path
import time

from reference_inventory import digest
from test_main_chapters_player import await_value, payload, prepare_slot_locks
from test_notes_player import playing
from test_unlock_room_player import save


def verify(player, resources, room, inventory, output):
    project = room / "project.azureproject"
    assert json.loads(project.read_bytes())["startupScene"] == "assets:/boot.azurelevel"
    source = json.loads(inventory.read_bytes())["groups"]
    ordered = sorted((int(g["EpisodeNumber"]), g["ID"]) for g in source if int(g["Scenario"]) == 1)
    assert [n for n, _ in ordered[:31]] == list(range(1, 32))
    threshold = json.loads((room / "work-progression-receipt.json").read_bytes())["levelThresholds"][31]
    output.mkdir()
    cases = {}
    for episode, experience in ((30, 0), (31, threshold - .1)):
        profile = output / f"profile-{episode}"
        played = ["tutorial_01", *(group for _, group in ordered[:episode])]
        unlocks = [1, played, [], []]
        save(profile, project, "room-unlocks", unlocks)
        save(profile, project, "work-calendar", [2, [], [32, experience, 0], 0])
        prepare_slot_locks(profile)
        with playing(player, project, resources, profile, output / f"settle-{episode}") as (click, _, _, _):
            click("timer-mode-button")
            click("timer-toggle-button")
            time.sleep(1.5)
            click("timer-end-button")
            result = await_value(lambda: payload(profile, "work-calendar"), lambda v: bool(v[1]) and v[3] == 0, 10)
            if episode == 30:
                assert result[2][:2] == [32, 0], result
            else:
                assert result[2][0] == 33 and result[2][1] >= 0, result
        assert payload(profile, "room-unlocks") == unlocks
        cases[str(episode)] = {"before": [32, experience, 0], "after": result[2], "settledSeconds": result[1][0][1][0][1]}
    with playing(player, project, resources, profile, output / "reopened") as (click, _, _, _):
        click("timer-stats")
        click("calendar-prev-month")
        click("calendar-next-month")
        click("timer-stats")
        click("opening-story-log")
        click("opening-story-log-next")
    assert payload(profile, "work-calendar") == result and payload(profile, "room-unlocks") == unlocks
    for folder in ("settle-30", "settle-31", "reopened"):
        log = (output / folder / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log, folder
    report = dict(cases=cases, coldLevel=result[2][0], independentPlayers=3, threshold=threshold,
                  playerSHA256=digest(player), scriptSHA256=digest(room / "assets/pomodoro.lua"),
                  inventorySHA256=digest(inventory), sourcePrerequisites=[g for _, g in ordered[:31]])
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "inventory", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    verify(**vars(parser.parse_args()))
