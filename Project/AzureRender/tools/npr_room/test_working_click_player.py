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


def verify(player, resources, room, output, paused_only=False, phase="work", time_band=None, cue_period=False):
    project = room / "project.azureproject"
    assert json.loads(project.read_bytes())["startupScene"] == "assets:/boot.azurelevel"
    receipt = json.loads((room / "voice-receipt.json").read_bytes())
    pools = receipt["workResponses" if phase == "work" else "restResponses"]
    groups = {Path(row["asset"]).name: (band, row) for band, rows in pools.items() for row in rows}
    expected = ({"common": 23, "morning": 5, "noon": 5, "evening": 5, "night": 5} if phase == "work" else
                {"common": 20, "noon": 5, "night": 11})
    if cue_period:
        expected.update(morning=10, evening=5)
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
        cues = {}
        queried = {}
        motions = json.loads((room / "timer-motion-receipt.json").read_bytes())["motions"] if cue_period else {}
        def observe(state):
            voices = opened_voice(folder)
            if not voices or voices[-1] not in groups:
                return
            row = groups[voices[-1]][1]
            if "animationCue" not in row or row["group"] in cues:
                return
            motion = motions[str(row["bodyMotion"])]
            parts = [part for part in state["animations"] if part["node"].startswith("heroine-")]
            if not parts or parts[0]["clip"] != motion["clipIndex"]:
                return
            assert len(parts) == 7 and len({(part["clip"], part["time"]) for part in parts}) == 1
            marker = motion["cues"][str(row["animationCue"])]
            assert parts[0]["time"] + 1 / 60 >= marker, (row["group"], parts[0]["time"], marker)
            cues[row["group"]] = dict(motion=row["bodyMotion"], clip=motion["clipIndex"], cue=row["animationCue"],
                                      marker=marker, firstObservedClipSeconds=parts[0]["time"], parts=len(parts))
        def ready(window, call):
            queried["call"] = call
        with playing(player, project, resources, profile, folder,
                     on_state=observe if cue_period else None, on_ready=ready if cue_period else None) as (click, press, _, _):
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
                time.sleep(.08 if cue_period else .3)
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
            if cue_period:
                # Observe the end of the final click before ending the timer.
                deadline = time.monotonic() + 25
                while True:
                    state = json.loads(queried["call"]("query", name="game.state"))
                    observe(state)
                    parts = [part for part in state["animations"] if part["node"].startswith("heroine-")]
                    if len(parts) == 7 and all(part["clip"] == 0 for part in parts):
                        break
                    assert time.monotonic() < deadline, "Break motion did not return to idle"
                    time.sleep(.08)
                assert set(cues) == {row["group"] for row in pools[band] if "animationCue" in row}, cues
                observed[-1]["nativeMotionCues"] = cues
            click("timer-end-button")
        log = (folder / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log, folder
    report = dict(phase=phase, processTimeZone=os.environ.get("TZ"), playerSHA256=digest(player), projectSHA256=digest(project),
                  controllerSHA256=digest(room / "assets/pomodoro.lua"), sourceInventorySHA256=receipt["storySHA256"],
                  authoredGroups={k: len(v) for k, v in pools.items()}, observed=observed)
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def daytime(player, resources, room, output, cue_period=False):
    output.mkdir()
    periods = (("break", "morning", 8), ("break", "evening", 18)) if cue_period else (
        ("work", "morning", 8), ("work", "noon", 14), ("work", "evening", 18), ("break", "noon", 14))
    for phase, band, hour in periods:
        utc_hour = datetime.now(timezone.utc).hour
        offset = (hour - utc_hour + 12) % 24 - 12
        # Windows CRT interprets the POSIX TZ offset as hours west of UTC.
        with patch.dict(os.environ, {"TZ": f"AZR{-offset:+03d}"}):
            verify(player, resources, room, output / (phase + "-" + band), phase=phase, time_band=band, cue_period=cue_period)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "resources", "room", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    cli.add_argument("--phase", choices=("work", "break"), default="work")
    cli.add_argument("--paused-only", action="store_true")
    cli.add_argument("--daytime", action="store_true")
    cli.add_argument("--break-cues", action="store_true")
    args = cli.parse_args()
    if args.daytime or args.break_cues:
        daytime(args.player, args.resources, args.room, args.output, args.break_cues)
    else:
        verify(args.player, args.resources, args.room, args.output, args.paused_only, args.phase)
