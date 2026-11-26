"""Replay complete timer voice rounds through the normal room controls."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.room_geometry import copy_room_asset
from test_birthday_story_player import until
from test_notes_player import playing
from test_room_voice_player import opened_voice
from reference_inventory import digest


def draw_fixture(room, target):
    shutil.copytree(room, target, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
    script = target / "assets/pomodoro.lua"
    program = script.read_text(encoding="utf-8")
    anchor = "timerVoice = new_timer_voice_action(timer_voice_program, setHeroineState,"
    assert program.count(anchor) == 1
    # Keep both complete banks. The second start shuffle proposes the preceding last episode first.
    fixed_random = """local initialShuffle = true
        timer_voice_program.random = function(limit)
            if not limit then return .999 end
            if limit == 15 then
                if not initialShuffle then return 1 end
                initialShuffle = false
            end
            return limit
        end
        """
    script.write_text(program.replace(anchor, fixed_random + anchor), encoding="utf-8", newline="\n")
    return target / "project.azureproject"


def voice_after(click, button, output, rows):
    before = len(opened_voice(output))
    click(button)
    until(lambda: len(opened_voice(output)) > before, 15, f"No voice after {button}")
    new = opened_voice(output)[before:]
    assert len(new) == 1 and new[0] in rows, (button, new)
    row = rows[new[0]]
    time.sleep(row["frames"] / row["sampleRate"] + .08)
    return row


def index_rows(rows):
    indexed = {Path(row["asset"]).name: row for row in rows}
    assert len(indexed) == len(rows)
    return indexed


def verify(player, resources, room, catalog, output):
    data = json.loads(catalog.read_bytes())
    receipt = json.loads((room / "timer-voice-receipt.json").read_bytes())
    assert not receipt["cueReplay"] and receipt["catalogSHA256"] == digest(catalog)
    output.mkdir()
    project = draw_fixture(room, output / "deterministic-room")
    profile = output / "profile"
    media = {item["asset"]: item["sha256"] for item in data["media"]}
    runs = []
    for mode, start, finish in (("pomodoro", "4", "6"), ("countup", "3000", "3200")):
        starts = index_rows(data["groups"][start])
        finishes = index_rows(data["groups"][finish])
        assert starts.keys().isdisjoint(finishes) and len(starts) == 15
        seen = {}
        draws = []
        folder = output / mode
        with playing(player, project, resources, profile, folder) as (click, _, _, _):
            if mode == "countup":
                click("timer-mode-button")
            for expected in [*range(1, 16), *range(2, 15), 1, 15]:
                first = voice_after(click, "timer-toggle-button", folder, starts)
                assert first["episode"] == expected, (mode, expected, first["group"])
                last = voice_after(click, "timer-end-button", folder, finishes)
                draws.append([first["group"], last["group"]])
                for row in (first, last):
                    if row["group"] not in seen:
                        asset_hash = digest(room / "assets" / row["asset"])
                        assert asset_hash == media[row["asset"]]
                        seen[row["group"]] = dict(group=row["group"], row=row["row"], audioGuid=row["audioGuid"],
                                                  audioSHA256=asset_hash)
        count = len(finishes)
        assert len({pair[1] for pair in draws[:count]}) == count and draws[count-1][1] != draws[count][1]
        assert len(seen) == len(starts) + count
        runs.append(dict(mode=mode, draws=draws, groups=list(seen.values())))
    # The ordinary controller retains count-up mode and initializes the source random list on cold entry.
    cold = output / "cold"
    normal = room / "project.azureproject"
    with playing(player, normal, resources, profile, cold) as (click, _, _, _):
        save, = profile.glob("project-*/save-timer-mode.json")
        assert json.loads(save.read_bytes())["payload"] == [1, 1]
        restored = voice_after(click, "timer-toggle-button", cold, index_rows(data["groups"]["3000"]))
    verification = dict(playerSHA256=digest(player), controllerSHA256=digest(room / "assets/pomodoro.lua"),
                        replayControllerSHA256=digest(project.parent / "assets/pomodoro.lua"),
                        sourceInventorySHA256=data["storySHA256"], catalogSHA256=digest(catalog),
                        coldCountupGroup=restored["group"], processes=3, observed=runs)
    (output / "verification.json").write_text(json.dumps(verification, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for key in ("player", "resources", "room", "catalog", "output"):
        cli.add_argument("--" + key, type=Path, required=True)
    verify(**vars(cli.parse_args()))
