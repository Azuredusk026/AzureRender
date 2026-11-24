"""Play the active time-of-day rotation using the normal timer and talk controls."""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import time
from unittest.mock import patch

from reference_inventory import digest
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def band_at(hour):
    if 6 <= hour < 11:
        return "morning"
    if 11 <= hour < 17:
        return "noon"
    if 17 <= hour < 20:
        return "evening"
    return "night"


def verify(player, resources, room, output, paused_only=False, phase="work", time_band=None):
    project = room / "project.azureproject"
    assert json.loads(project.read_bytes())["startupScene"] == "assets:/boot.azurelevel"
    receipt = json.loads((room / "voice-receipt.json").read_bytes())
    pools = receipt["workResponses" if phase == "work" else "restResponses"]
    groups = {Path(row["asset"]).name: (band, row) for band, rows in pools.items() for row in rows}
    expected = ({"common": 23, "morning": 5, "noon": 5, "evening": 5, "night": 5} if phase == "work" else
                {"common": 20, "noon": 5, "night": 11})
    assert {k: len(v) for k, v in pools.items()} == expected
    assert len(groups) == sum(expected.values())
    output.mkdir()
    profile = output / "profile"
    if phase == "break":
        save(profile, project, "pomodoro-settings", [1, 25, 20, 2])
    observed = []
    runs = ("paused",) if paused_only else ("rotation", "reopened")
    if time_band:
        runs = ("timed",)
    for name in runs:
        folder = output / name
        with playing(player, project, resources, profile, folder) as (click, press, _, _):
            click("timer-toggle-button")
            if phase == "break":
                key, = json.loads(project.read_bytes())["runtime"]["input"]["timer-skip"]
                press(key, domain="game")
            if name == "paused" or (phase == "break" and name == "reopened"):
                click("timer-toggle-button")
            band = time_band or band_at(datetime.now().hour)
            size = len(pools["common"]) + len(pools.get(band, []))
            count = size if name in ("rotation", "timed") else 1
            wanted = {Path(row["asset"]).name for row in pools.get(band, [])} if time_band else set()
            if time_band:
                assert wanted, (phase, band)
            seen = []
            deadline = time.monotonic() + count * 24 + 45
            while len(seen) < count and (not wanted or not wanted.issubset(seen)):
                assert time.monotonic() < deadline, (name, len(seen), count)
                click("room-voice-talk", wait=12)
                time.sleep(.3)
                seen = [clip for clip in opened_voice(folder) if clip in groups]
            if not time_band:
                assert band_at(datetime.now().hour) == band, "Rotation crossed a local clock boundary"
            assert len(seen) == len(set(seen))
            if time_band:
                assert wanted.issubset(seen), (phase, band, wanted.difference(seen))
            else:
                assert len(seen) == count, (phase, band, count, seen)
            assert all(groups[clip][0] in ("common", band) for clip in seen)
            if name == "rotation":
                assert {groups[clip][0] for clip in seen} == ({"common", band} if band in pools else {"common"})
            observed.append({"run": name, "localTimeBand": band, "groups": [
                {"group": groups[clip][1]["group"], "row": groups[clip][1]["sourceRow"],
                 "audioGuid": groups[clip][1]["audioGuid"]} for clip in seen]})
            click("timer-end-button")
        log = (folder / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log, folder
    report = dict(phase=phase, processTimeZone=os.environ.get("TZ"), playerSHA256=digest(player), projectSHA256=digest(project),
                  controllerSHA256=digest(room / "assets/pomodoro.lua"), sourceInventorySHA256=receipt["storySHA256"],
                  authoredGroups={k: len(v) for k, v in pools.items()}, observed=observed)
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def daytime(player, resources, room, output):
    output.mkdir()
    for phase, band, hour in (("work", "morning", 8), ("work", "noon", 14), ("work", "evening", 18),
                              ("break", "noon", 14)):
        utc_hour = datetime.now(timezone.utc).hour
        offset = (hour - utc_hour + 12) % 24 - 12
        # Windows CRT interprets the POSIX TZ offset as hours west of UTC.
        with patch.dict(os.environ, {"TZ": f"AZR{-offset:+03d}"}):
            verify(player, resources, room, output / (phase + "-" + band), phase=phase, time_band=band)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "resources", "room", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    cli.add_argument("--phase", choices=("work", "break"), default="work")
    cli.add_argument("--paused-only", action="store_true")
    cli.add_argument("--daytime", action="store_true")
    args = cli.parse_args()
    if args.daytime:
        daytime(args.player, args.resources, args.room, args.output)
    else:
        verify(args.player, args.resources, args.room, args.output, args.paused_only, args.phase)
