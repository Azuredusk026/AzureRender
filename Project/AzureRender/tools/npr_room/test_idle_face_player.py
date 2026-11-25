"""Replay the complete ordinary click cycle and read its native facial expression field."""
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

OBSERVER = """
local normalUpdate, stage, prior, stopped, closed = update, 0, nil, 0, false
function update(dt)
    normalUpdate(dt)
    local audio = self:find("room-voice")
    local actor = self:find("heroine-face")
    if not audio or not actor then return end
    local asset = audio:get("azure.audio-source", "asset")
    if prior ~= asset then prior, stage, stopped, closed = asset, 0, 0, false end
    local t = audio:audio_position()
    if audio:audio_playing() and stage < 2 and t >= (.4 + stage * .3) then
        stage = stage + 1
        local pose = actor:get("azure.animator", "expression")
        self:write_save("face-observe-" .. stage, {1, asset, t, pose})
    elseif stage == 2 and not audio:audio_playing() and not closed then
        stopped = stopped + dt
        if stopped >= 0.42 then
            closed = true
            self:write_save("face-mouth-closed", {1, asset, stopped, actor:get("azure.animator", "expression")})
        end
    elseif stage == 2 and not audio:audio_playing() and actor:get("azure.animator", "expression") == "" then
        stage = 3
        self:write_save("face-released", {1, asset})
    end
end
"""


def payload(profile, slot):
    deadline = time.monotonic() + 2
    while True:
        paths = list(profile.glob(f"project-*/save-{slot}.json"))
        if not paths:
            return None
        try:
            return json.loads(paths[0].read_bytes())["payload"]
        except (FileNotFoundError, PermissionError):
            if time.monotonic() >= deadline:
                raise
            time.sleep(.02)


def check_pose(samples, face, program, targets):
    tracks = program["facial"][str(max(0, face))]
    constants = {targets[index-1]: curve for index, curve in tracks["curves"] if isinstance(curve, (float, int))}
    mouth = {targets[index-1] for index, _ in program["voiced"]["curves"]}
    masks = [{m["targetId"]: m["weight"] for m in json.loads(sample[3])["morphs"]} for sample in samples]
    for values in masks:
        assert all(abs(values[key] - value) < 1e-6 for key, value in constants.items() if key not in mouth)
    movement = max(abs(masks[1][key] - masks[0][key]) for key in mouth)
    assert movement > .001, (face, samples[0][2], samples[1][2], movement)
    return movement


def check_closed_mouth(profile, asset, row, meta):
    sample = payload(profile, "face-mouth-closed")
    assert sample and sample[1] == asset and sample[2] >= 0.42 and sample[3], row["group"]
    weights = {item["targetId"]: item["weight"] for item in json.loads(sample[3])["morphs"]}
    targets, program = meta["targets"], meta["program"]
    silent = program["silent"]["curves"]
    closed = {targets[index - 1]: weights[targets[index - 1]] for index, _ in silent}
    for index, expected in silent:
        assert abs(closed[targets[index - 1]] - expected) < 1e-6, row["group"]
    facial = program["facial"][str(max(row["faceMotion"], 0))]["curves"]
    retained = {index for index, _ in facial + silent}
    for index, _ in program["voiced"]["curves"]:
        if index not in retained:
            assert targets[index - 1] not in weights, row["group"]
    return sample[2], closed


def verify(player, resources, room, inventory, output):
    output.mkdir()
    meta = json.loads((room / "idle-face-receipt.json").read_bytes())
    assert meta["storySHA256"] == digest(inventory)
    story = json.loads(inventory.read_bytes())
    voice = json.loads((room / "voice-receipt.json").read_bytes())
    by_file = {Path(r["asset"]).name: r for r in voice["responses"]}
    assert len(by_file) == 23
    target, profile = output / "room", output / "profile"
    shutil.copytree(room / "assets", target / "assets", copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
    project = target / "project.azureproject"
    shutil.copyfile(room / project.name, project)
    script = target / "assets/pomodoro.lua"
    with script.open("a", encoding="utf-8", newline="\n") as stream:
        stream.write(OBSERVER)
    folder = output / "rotation"
    groups = []
    with playing(player, project, resources, profile, folder) as (click, _, _, screenshot):
        for index in range(24):
            click("room-voice-talk")
            until(lambda: len(opened_voice(folder)) == index + 1, 10, "Missing ordinary click voice")
            filename = opened_voice(folder)[-1]
            if index == 23:
                assert filename != opened_voice(folder)[-2]
            row = by_file[filename]
            asset = "assets:/" + row["asset"]
            def observed():
                value = payload(profile, "face-observe-2")
                return value and value[1] == asset
            until(observed, 12, f"Missing speaking face for {filename}")
            samples = [payload(profile, "face-observe-" + str(i)) for i in (1, 2)]
            assert samples[0][1] == samples[1][1] == asset
            movement = check_pose(samples, row["faceMotion"], meta["program"], meta["targets"])
            if index == 0:
                screenshot("first-speaking.png")
            until(lambda: payload(profile, "face-released") == [1, asset], 18, "Missing neutral face after speech")
            silence, closed = check_closed_mouth(profile, asset, row, meta)
            position, = story["commandsByGroup"][row["group"]]
            groups.append(dict(group=row["group"], row=position, audioGuid=row["audioGuid"], faceMotion=row["faceMotion"],
                               sourceSHA256=digest(room / "assets" / row["asset"]), mouthWeightDelta=movement, speakingTimes=[s[2] for s in samples],
                               silenceSeconds=silence, silentWeights=closed))
    assert len({g["group"] for g in groups[:23]}) == 23
    assert len(groups) == 24 and groups[-1]["group"] != groups[-2]["group"]
    log = (folder / "stderr.log").read_text(encoding="utf-8")
    assert all(error not in log for error in ("Expression skeleton fingerprint mismatch", "[warning][script]", "[error][script]"))
    report = dict(sourceInventorySHA256=meta["storySHA256"], playerSHA256=digest(player),
                  productionControllerSHA256=digest(room / "assets/pomodoro.lua"), observerControllerSHA256=digest(script),
                  assemblySHA256=digest(room / "idle-face-receipt.json"), firstFrameSHA256=digest(folder / "first-speaking.png"),
                  observed=[dict(run="rotation", groups=groups)], repeatAvoided=True, releasedExpressions=len(groups))
    (output / "verification.json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "inventory", "output"):
        parser.add_argument("--"+name, type=Path, required=True)
    verify(**vars(parser.parse_args()))
