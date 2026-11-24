"""Replay a source-locked loop choice through a private route project's actual Player UI."""
import argparse
import json
from pathlib import Path
import time

from test_notes_player import playing
from test_room_voice_player import opened_voice
from reference_inventory import digest


def verify(player, resources, route, output):
    data = json.loads((route / "route-receipt.json").read_bytes())
    assert (data["group"], data["first"], data["last"]) == ("main_32", 985, 998)
    assert digest(route / "assets/route.lua") == data["scriptSHA256"]
    clips = {Path(name).name: int(row) for row, name in data["voices"].items()}
    assert set(clips.values()) == {985, 986, 987, 988, 998}
    output.mkdir()
    profile = output / "profile"
    reports = []
    for select in (False, True):
        stage = output / ("reopen" if select else "interrupt")
        with playing(player, route / "project.azureproject", resources, profile, stage) as (click, _, _, capture):
            click("opening-story-start", wait=5)
            # Observe two source voices before selecting. This covers the loop
            # itself even if the UI would accept an early selection.
            deadline = time.monotonic() + 60
            while len(opened_voice(stage)) < 2:
                assert time.monotonic() < deadline, opened_voice(stage)
                time.sleep(.2)
            rows = [clips[name] for name in opened_voice(stage)]
            assert rows[0] != rows[1] and set(rows) <= {985, 986, 987, 988}, rows
            if select:
                click("opening-story-option-1")
                deadline = time.monotonic() + 40
                while 998 not in [clips[v] for v in opened_voice(stage)]:
                    assert time.monotonic() < deadline
                    time.sleep(.2)
                capture("result.png")
            else:
                capture("loop.png")
        trace = [clips[name] for name in opened_voice(stage)]
        assert (998 in trace) == select
        assert not list(profile.glob("project-*/save-room-unlocks.json"))
        reports.append(trace)
    report = dict(group=data["group"], optionRow=990, targetRow=991, resultRow=998,
                  sourceRowsByProcess=reports, chapterCompletionWritten=False,
                  inventorySHA256=data["inventorySHA256"], scriptSHA256=data["scriptSHA256"],
                  playerSHA256=digest(player), scope="Private dialogue route preview, source rows 985 through 998")
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "resources", "route", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    verify(**vars(cli.parse_args()))
