"""Exercise the original clock and worked-time selectors with deterministic Player inputs."""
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

# Each step supplies a civil time and newly completed work seconds. Selection stays in the room script.
CASES = {
    "daytime": [("202611250705", 0, "clock", 1), ("202611251205", 0, "clock", 2),
                ("202611251705", 0, "clock", 3)],
    "midnight": [("202611250005", 0, "clock", 4), ("202611250015", 0, "clock", 5)],
    "worked": [("202611250900", 7200, "worked", 1), ("202611250910", 10800, "worked", 2),
               ("202611250920", 18000, "worked", 3), ("202611260900", 0, "worked", 4)],
}


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Missing unique replay input: {old}")
    return text.replace(old, new)


def fixture(text, steps):
    values = ",".join(f'{{"{stamp}",{amount}}}' for stamp, amount, _, _ in steps)
    setup = """
    local dates = {STEPS}
    local index, elapsed, applied = 1, 0, 0
    local function timestamp()
        local sample = dates[math.min(index, #dates)]
        if applied ~= index and dates[index] then
            applied = index
            clock:work(sample[2])
            clock:work(0)
        end
        local minute = tonumber(sample[1]:sub(11, 12)) + math.floor(elapsed / 60)
        return sample[1]:sub(1, 10) .. string.format("%02d%02d", minute, math.floor(elapsed) % 60)
    end
    """.replace("STEPS", values)
    text = replace_once(text, "local clock = new_self_talk_clock(config.timing, random)",
                        "local clock = new_self_talk_clock(config.timing, function(n) return n and 1 or 0 end)" + setup)
    # Cap within the same time window even if a slow worker delivers a delayed frame.
    text = replace_once(text, "local stamp = host:local_datetime()",
                        "if not busy then elapsed = math.min(elapsed + 2, 180) end\n        local stamp = timestamp()")
    take = "clock:take(stamp, resting, not busy, enabled)"
    return replace_once(text, "return " + take, "local bank, episode = " + take +
                        "\n        if bank then index, elapsed = index + 1, 0 end\n        return bank, episode")


def verify(player, resources, room, inventory, output):
    output.mkdir()
    receipt = json.loads((room / "self-talk-receipt.json").read_bytes())
    assert receipt["storySHA256"] == digest(inventory)
    project = output / "room/project.azureproject"
    assets = project.parent / "assets"
    shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
    shutil.copyfile(room / project.name, project)
    script = assets / "pomodoro.lua"
    original = script.read_text(encoding="utf-8")
    report = dict(sourceInventorySHA256=digest(inventory), playerSHA256=digest(player),
                  productionControllerSHA256=digest(script), observed=[])
    for name, steps in CASES.items():
        script.write_text(fixture(original, steps), encoding="utf-8", newline="\n")
        folder = output / name
        with playing(player, project, resources, folder.with_suffix(".profile"), folder) as (_, _, _, screenshot):
            expected = [receipt["groups"][bank][episode-1] for _, _, bank, episode in steps]
            until(lambda: len(opened_voice(folder)) >= len(expected), 100, f"Missing time-gated speech: {name}")
            assert opened_voice(folder)[:len(expected)] == [Path(row["asset"]).name for row in expected], opened_voice(folder)
            screenshot("last.png")
            time.sleep(.15)
        observed = [dict(group=row["group"], row=row["sourceRow"], audioGuid=row["audioGuid"],
                         sourceSHA256=digest(assets / row["asset"])) for row in expected]
        report["observed"].append(dict(run=name, groups=observed, frameSHA256=digest(folder / "last.png"),
                                       fixtureSHA256=digest(script)))
    (output / "verification.json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("player", "resources", "room", "inventory", "output"):
        parser.add_argument("--"+field, type=Path, required=True)
    verify(**vars(parser.parse_args()))
