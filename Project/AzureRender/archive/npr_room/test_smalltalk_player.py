"""Exercise the unlocked heatstroke talk and its one-time result in normal Player processes."""
import argparse
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.room_geometry import copy_room_asset
from reference_inventory import digest
from test_birthday_story_player import until
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def payload(profile, slot):
    files = list(profile.glob(f"project-*/save-{slot}.json"))
    return json.loads(files[0].read_bytes())["payload"] if files else None


def with_smalltalk_draw(program, draw):
    call = "function() return translate(opening_tags) end, setHeroineState"
    signatures = [call + ")", call + ", chapterPerformance)"]
    matches = [anchor for anchor in signatures if anchor in program]
    if len(matches) != 1 or program.count(matches[0]) != 1:
        raise ValueError("Expected one normal room small-talk selector")
    anchor = matches[0]
    return program.replace(anchor, anchor[:-1] + f", function(n) return {draw} end)")


def sample_penguin_layers(program):
    # Test-room observation only. Sample each spoken row after its fade-in.
    sites = [
        ("local performance = {idleFace = face}",
         "local sampledRow, spokenSeconds\n    local performance = {idleFace = face}"),
        ("local look = assert(settings.look[tostring(row.row)])",
         "sampledRow, spokenSeconds = row.row, 0\n            local look = assert(settings.look[tostring(row.row)])"),
        ("face:voice(speaking)\n            face:update(dt)",
         """face:voice(speaking)
            face:update(dt)
            if speaking and sampledRow then
                spokenSeconds = spokenSeconds + dt
                if spokenSeconds >= .45 then
                    host:write_save("room-penguin-layer-" .. sampledRow, {
                        host:find("heroine-face"):get("azure.animator", "expression"),
                        host:find("heroine-body"):get("azure.animator", "expression")})
                    sampledRow = nil
                end
            end"""),
    ]
    for anchor, replacement in sites:
        assert program.count(anchor) == 1, anchor
        program = program.replace(anchor, replacement)
    return program


def verify(player, resources, room, output, penguin=False):
    output.mkdir()
    tea = json.loads((room / "smalltalk-receipt.json").read_bytes())
    receipt = json.loads((room / "smalltalk-penguin-receipt.json").read_bytes()) if penguin else tea
    group, award = receipt["group"], "SMALL_TALK_HEATSTROKE"
    expected = [Path(row["asset"]).name for row in receipt["clips"]]
    assert len(expected) == 6 and all(digest(room / "assets" / row["asset"]) == row["sha256"] for row in receipt["clips"])
    target, profile = output / "room", output / "profile"
    shutil.copytree(room / "assets", target / "assets", copy_function=copy_room_asset,
                    ignore=shutil.ignore_patterns(".azure"))
    project = target / "project.azureproject"
    shutil.copyfile(room / project.name, project)
    script = target / "assets/pomodoro.lua"
    program = script.read_text(encoding="utf-8")
    draw = "n or .04" if penguin else "n and 1 or .04"
    layered = penguin and (room / "penguin-room-integration-receipt.json").is_file()
    program = with_smalltalk_draw(program, draw)
    if layered:
        program = sample_penguin_layers(program)
    script.write_text(program, encoding="utf-8", newline="\n")
    baseline = [1, ["tutorial_01", "main_01"], [], []]
    if penguin:
        baseline[1] += [f"main_{i:02}" for i in range(2, 10)] + [tea["group"]]
        save(profile, project, "room-unlocks", baseline)
    locked = output / "locked"
    with playing(player, project, resources, profile, locked) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(locked), 12, "Missing ordinary response while chapter one is locked")
        idle = json.loads((room / "voice-receipt.json").read_bytes())["responses"]
        ordinary = {Path(row["asset"]).name for row in idle}
        if penguin:
            assert opened_voice(locked) == [Path(tea["clips"][0]["asset"]).name]
        else:
            assert opened_voice(locked)[0] in ordinary
    if penguin:
        baseline[1].append("main_10")
    save(profile, project, "room-unlocks", baseline)
    first = output / "interrupted"
    with playing(player, project, resources, profile, first) as (click, _, _, screenshot):
        click("room-voice-talk")
        until(lambda: opened_voice(first), 12, "Missing first small talk line")
        assert opened_voice(first) == expected[:1]
        screenshot("first.png")
    assert payload(profile, "room-unlocks") == baseline
    assert award not in (payload(profile, "room-achievements") or [1, []])[1]
    second = output / "completed"
    samples, connection, sequence = set(), {}, []
    loop_index = receipt["motions"]["Motion14_Loop_Lookpenguin"]["clipIndex"] if penguin else None
    def ready(_, call): connection["call"] = call
    def completed():
        state = json.loads(connection["call"]("query", name="game.state"))
        assert not state["scriptErrors"] and not state["presentationErrors"]
        parts = [item for item in state["animations"] if item["node"].startswith("heroine-")]
        assert len(parts) == 7 and len({(part["clip"], part["time"]) for part in parts}) == 1
        index = parts[0]["clip"]
        if index == loop_index and index not in samples:
            connection["screenshot"]("look.png")
        samples.add(index)
        if not sequence or sequence[-1] != index:
            sequence.append(index)
        return group in payload(profile, "room-unlocks")[1]
    with playing(player, project, resources, profile, second, on_ready=ready) as (click, _, _, screenshot):
        connection["screenshot"] = screenshot
        click("room-voice-talk")
        until(completed, 165, "Missing small talk completion")
        assert opened_voice(second) == expected
        click("room-voice-talk", wait=4)
        until(lambda: len(opened_voice(second)) > len(expected), 12, "Missing ordinary reply after small talk")
        assert opened_voice(second)[-1] in ordinary
    assert payload(profile, "room-unlocks") == [1, [*baseline[1], group], [], []]
    awards = payload(profile, "room-achievements")
    assert (awards or [1, []])[1].count(award) == (0 if penguin else 1)
    if penguin:
        assert not any(name.startswith("SMALL_TALK_") for name in (awards or [1, []])[1])
    graph = json.loads((room / "assets/heroine/humanoid-motion.json").read_bytes())
    names = {"story-BreakBase004", "story-Base001", "story-Motion1_Start_FrustrationRight", "story-Base001_Motion12_Start_Nod"}
    if penguin:
        names = {"story-Base001", *("story-" + name for name in receipt["motions"])}
    required = {entry["clip"] for entry in graph["states"] if entry["name"] in names}
    assert len(required) == 4 and required <= samples, (required, samples)
    final = output / "seen"
    with playing(player, project, resources, profile, final) as (click, _, _, _):
        click("room-voice-talk")
        until(lambda: opened_voice(final), 12, "The previously seen talk did not pass its four-percent draw")
        assert opened_voice(final) == expected[:1]
    assert payload(profile, "room-achievements") == awards
    for run in (locked, first, second, final):
        log = (run / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log
    report = dict(group=group, rows=receipt.get("rows", [r["row"] for r in receipt["clips"]]), audioSHA256=[r["sha256"] for r in receipt["clips"]],
                  sourceInventorySHA256=receipt["storySHA256"], playerSHA256=digest(player), award=None if penguin else award,
                  intervalSeconds=receipt["intervalSeconds"],
                  nativePoseSHA256=receipt["sampleSHA256"], observedAnimationClips=sorted(samples), synchronizedParts=7,
                  productionControllerSHA256=digest(room / "assets/pomodoro.lua"), fixtureControllerSHA256=digest(script),
                  drawPercent=4, lockedResponse=opened_voice(locked)[0], interruptedAt=receipt["clips"][0]["row"], seenReopened=True,
                  firstFrameSHA256=digest(first / "first.png"), processes=4)
    if penguin:
        sequence_names = ("Base001_Motion14_Start_LookPenguin", "Motion14_Loop_Lookpenguin", "Motion14_End_Lookpenguin")
        indices = [receipt["motions"][name]["clipIndex"] for name in sequence_names]
        assert any(sequence[i:i+3] == indices for i in range(len(sequence)-2)), sequence
        stamps = [int(line.split("]",1)[0][1:]) for line in (second / "stderr.log").read_text(encoding="utf-8").splitlines()
                  if " source: " in line and Path(line.rsplit(" source: ", 1)[1]).name in expected]
        loops = {item["clip"]: item["loop"] for item in graph["states"] if item["name"].startswith("smalltalk-penguin-")}
        assert [loops[i] for i in indices] == [False, True, False]
        gap = (stamps[1] - stamps[0]) / 1000
        assert gap >= receipt["clips"][0]["seconds"] + 3 - .2, gap
        report.update(animationSequence=sequence, loopFrameSHA256=digest(second / "look.png"),
                      graphSHA256=digest(room / "assets/heroine/humanoid-motion.json"), audioRows=[r["row"] for r in receipt["clips"]], firstVoiceGapSeconds=gap,
                      firstVoiceSeconds=receipt["clips"][0]["seconds"], unlock="main_10")
    else:
        report.update(poseIndex=receipt["clipIndex"], poseFrames=receipt["frames"])
    if layered:
        samples = []
        for voice in receipt["clips"]:
            face, body = map(json.loads, payload(profile, f"room-penguin-layer-{voice['row']}"))
            weights = {m["targetId"]: m["weight"] for m in face["morphs"]}
            assert len(body["bones"]) == 7 and any(value > 0 for value in weights.values())
            samples.append(dict(row=voice["row"], bones=len(body["bones"]),
                                positiveMorphs={key: value for key, value in weights.items() if value > 0},
                                gazeOffsets=len(face.get("humanoidRotations", []))))
        assert len({tuple(sorted(r["positiveMorphs"])) for r in samples}) > 1
        assert any(r["gazeOffsets"] for r in samples)
        report.update(layeredRows=samples, deliveredFaceSHA256=digest(room / "assets/heroine/face.glb"))
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--penguin", action="store_true")
    verify(**vars(cli.parse_args()))
