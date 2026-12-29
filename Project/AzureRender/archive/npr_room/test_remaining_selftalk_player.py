"""Replay regular rest lines without prior Player evidence through the normal speech selector."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from test_birthday_story_player import until
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_selftalk_motion_player import sampler

EVIDENCE = Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room/evidence/2026-11-25/self-talk"
HOURS = {"common":"09", "morning":"08", "noon":"14", "evening":"18", "night":"21"}


def verify(player, resources, room, inventory, output):
    proof = json.loads((room / "self-talk-receipt.json").read_bytes())
    source_hash = digest(inventory)
    assert proof["storySHA256"] == source_hash and proof["timing"]["limit"] == 4
    covered = set()
    for filename in ("natural.json", "motions.json", "calendar.json"):
        report = json.loads((EVIDENCE/filename).read_bytes())
        assert report["sourceInventorySHA256"] == source_hash
        covered.update(r["group"] for case in report["observed"] for r in case["groups"])
    assert len(covered) == 19
    output.mkdir()
    project = output / "room/project.azureproject"
    assets = project.parent / "assets"
    shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
    shutil.copyfile(room / project.name, project)
    script = assets / "pomodoro.lua"
    original = script.read_text(encoding="utf-8")
    result = dict(sourceInventorySHA256=source_hash, playerSHA256=digest(player),
                  productionControllerSHA256=digest(script), observed=[])
    for bank, hour in HOURS.items():
        remainder = [r for r in proof["groups"][bank] if r["group"] not in covered]
        for start in range(0,len(remainder),4):
            rows = remainder[start:start+4]
            expected = [Path(row["asset"]).name for row in rows]
            episodes = [r["episode"] for r in rows]
            assert all("animationCue" not in r for r in rows)
            label = f"{bank}-{episodes[0]:02d}"
            folder = output / label
            script.write_text(sampler(original, bank, hour, episodes), encoding="utf-8", newline="\n")
            with playing(player, project, resources, folder.with_suffix(".profile"), folder) as (_, _, _, shot):
                until(lambda:len(opened_voice(folder)) >= len(rows), 110, f"Missing original rest speech: {label}")
                assert opened_voice(folder)[:len(rows)] == expected, (label, opened_voice(folder), expected)
                shot("last.png")
                if len(rows) == 4:
                    last = rows[-1]
                    time.sleep(last["frames"] / last["sampleRate"] + last["hold"] + 2)
                    assert opened_voice(folder) == expected, "Unexpected fifth speech in the same break"
            records = [dict(group=row["group"],row=row["sourceRow"],audioGuid=row["audioGuid"],
                            sourceSHA256=digest(assets/row["asset"])) for row in rows]
            result["observed"].append(dict(run=label, groups=records, frameSHA256=digest(folder/"last.png"),
                                           fixtureSHA256=digest(script)))
            covered.update(r["group"] for r in rows)
            (folder/"result.json").write_text(json.dumps(records,indent=2)+"\n",encoding="utf-8")
    assert covered == {r["group"] for bank in proof["groups"].values() for r in bank}
    (output/"verification.json").write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("player","resources","room","inventory","output"):
        parser.add_argument("--"+field,type=Path,required=True)
    verify(**vars(parser.parse_args()))
