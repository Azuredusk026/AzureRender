"""Replay every animation-cued spontaneous line with the original motion and audio."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_selftalk_calendar_player import fixture, replace_once

CASES = {
    "common": ("09", [4, 21, 22]),
    "morning": ("08", [2, 3, 5]),
    "noon": ("14", [3, 6]),
    "evening": ("18", [1]),
}


def sampler(program, band, hour, episodes):
    steps = [(f"20261125{hour}{i*5:02d}", 0, band, episode) for i, episode in enumerate(episodes)]
    text = fixture(program, steps)
    text = replace_once(text, "{lines = lines, order = {}}", "{key = key, lines = lines, order = {}}")
    draws = ",".join(map(str, episodes))
    # Supply Fisher–Yates draws for the original shuffle and choose the matching source bank.
    text = replace_once(text, "local other = math.random(index)", f"""
            local other = math.random(index)
            if pool.key == "self-{band}" then
                local expected = ({{{draws}}})[#order-index+1]
                if expected then
                    for i=1,index do if order[i] == expected then other=i; break end end
                end
            end""")
    choice = 2 if band == "common" else 1
    return replace_once(text, "and math.random(2) == 1",
                        f'and ((phase == "self" and {choice}) or math.random(2)) == 1')


def verify(player, resources, room, inventory, output):
    output.mkdir()
    project = output / "room/project.azureproject"
    assets = project.parent / "assets"
    shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
    shutil.copyfile(room / project.name, project)
    script = assets / "pomodoro.lua"
    program = script.read_text(encoding="utf-8")
    meta = json.loads((room / "self-talk-receipt.json").read_bytes())
    assert meta["storySHA256"] == digest(inventory)
    old = json.loads((room / "timer-motion-receipt.json").read_bytes())
    motions = {**old["motions"], **meta["motions"]}
    graph = json.loads((assets / "heroine/humanoid-motion.json").read_bytes())
    hands = [next(s["clip"] for s in graph["states"] if s["name"].startswith("self-talk-hands-")
                  and s["name"].endswith("." + name)) for name in
             ("Motion3_Start_PressHands", "Base001_Motion3_PressHands", "Motion3_End_PressHands")]
    report = dict(sourceInventorySHA256=digest(inventory), playerSHA256=digest(player),
                  productionControllerSHA256=digest(script), observed=[])
    for band, (hour, episodes) in CASES.items():
        rows = [meta["groups"][band][i-1] for i in episodes]
        expected = [Path(row["asset"]).name for row in rows]
        required = {motions[str(row["bodyMotion"])]["clipIndex"] for row in rows if row["bodyMotion"] != 3}
        has_hands = any(row["bodyMotion"] == 3 for row in rows)
        if has_hands:
            required.update(hands)
        folder = output / band
        script.write_text(sampler(program, band, hour, episodes), encoding="utf-8", newline="\n")
        observed, endpoint = [], {}
        def ready(_, call):
            endpoint["call"] = call
        with playing(player, project, resources, folder.with_suffix(".profile"), folder, on_ready=ready):
            deadline = time.monotonic() + 120
            while True:
                state = json.loads(endpoint["call"]("query", name="game.state"))
                assert not state["scriptErrors"] and not state["presentationErrors"]
                actors = [a for a in state["animations"] if a["node"].startswith("heroine-")]
                assert len(actors) == 7 and len({(a["clip"], a["time"]) for a in actors}) == 1
                clip = actors[0]["clip"]
                if not observed or observed[-1] != clip:
                    observed.append(clip)
                sounds = opened_voice(folder)
                assert sounds[:len(expected)] == expected[:len(sounds)], (band, sounds, expected)
                if len(sounds) >= len(expected) and required <= set(observed) and clip == 0:
                    break
                assert time.monotonic() < deadline, (band, sounds, observed, required)
                time.sleep(.06)
        if has_hands:
            start = observed.index(hands[0])
            assert observed[start:start+3] == hands, observed
        report["observed"].append(dict(run=band, synchronizedParts=7, clips=observed, fixtureSHA256=digest(script),
            groups=[dict(group=r["group"], row=r["sourceRow"], audioGuid=r["audioGuid"], bodyMotion=r["bodyMotion"],
                         animationCue=r["animationCue"], sourceSHA256=digest(assets/r["asset"])) for r in rows]))
    (output / "verification.json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("player", "resources", "room", "inventory", "output"):
        parser.add_argument("--"+field, type=Path, required=True)
    verify(**vars(parser.parse_args()))
