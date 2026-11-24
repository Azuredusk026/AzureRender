"""Play a full time-of-day rotation by clicking the character during normal work."""
import argparse
from datetime import datetime
import json
from pathlib import Path
import time

from reference_inventory import digest
from test_notes_player import playing
from test_room_voice_player import opened_voice


def band_at(hour):
    if 6 <= hour < 11:
        return "morning"
    if 11 <= hour < 17:
        return "noon"
    if 17 <= hour < 20:
        return "evening"
    return "night"


def verify(player, resources, room, output, paused_only=False):
    project = room / "project.azureproject"
    assert json.loads(project.read_bytes())["startupScene"] == "assets:/boot.azurelevel"
    receipt = json.loads((room / "voice-receipt.json").read_bytes())
    pools = receipt["workResponses"]
    groups = {Path(row["asset"]).name: (band, row) for band, rows in pools.items() for row in rows}
    assert len(groups) == 43
    output.mkdir()
    profile = output / "profile"
    observed = []
    for name in (("paused",) if paused_only else ("rotation", "reopened")):
        folder = output / name
        with playing(player, project, resources, profile, folder) as (click, _, _, _):
            click("timer-toggle-button")
            if name == "paused":
                click("timer-toggle-button")
            band = band_at(datetime.now().hour)
            size = len(pools["common"]) + len(pools[band])
            count = size if name == "rotation" else 1
            seen = []
            deadline = time.monotonic() + count * 24 + 45
            while len(seen) < count:
                assert time.monotonic() < deadline, (name, len(seen), count)
                click("room-voice-talk", wait=12)
                time.sleep(.3)
                seen = [clip for clip in opened_voice(folder) if clip in groups]
            assert band_at(datetime.now().hour) == band, "Time-of-day rotation crossed a local clock boundary"
            assert len(seen) == len(set(seen)) == count
            assert all(groups[clip][0] in ("common", band) for clip in seen)
            if name == "rotation":
                assert {groups[clip][0] for clip in seen} == {"common", band}
            observed.append({"run": name, "localTimeBand": band, "groups": [
                {"group": groups[clip][1]["group"], "row": groups[clip][1]["sourceRow"],
                 "audioGuid": groups[clip][1]["audioGuid"]} for clip in seen]})
            click("timer-end-button")
        log = (folder / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log, folder
    report = dict(playerSHA256=digest(player), projectSHA256=digest(project),
                  controllerSHA256=digest(room / "assets/pomodoro.lua"), sourceInventorySHA256=receipt["storySHA256"],
                  authoredGroups={k: len(v) for k, v in pools.items()}, observed=observed)
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "resources", "room", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    cli.add_argument("--paused-only", action="store_true")
    verify(**vars(cli.parse_args()))
