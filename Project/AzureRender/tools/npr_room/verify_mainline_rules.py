"""Verify the deployed room rules without modifying an earned Player profile."""

import argparse
import json
from pathlib import Path
from time import monotonic

from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.test_mainline_timer_player import TUTORIAL_ROWS
from tools.npr_room.test_pomodoro_runtime import run


def json_file(path):
    return json.loads(path.read_bytes())


def read_profile(source):
    profile = source / "profile"
    checkpoint = json_file(source / "checkpoint-cold-proof.json")
    payloads = {}
    for name, expected in checkpoint["slotSHA256"].items():
        path, = profile.glob(f"project-*/save-{name}.json")
        assert digest(path) == expected, path
        document = json_file(path)
        assert document["schemaVersion"] == 1
        payloads[name] = document["payload"]
    assert set(payloads) == {"room-unlocks", "work-calendar", "countup-session", "timer-mode"}
    assert payloads["room-unlocks"][1] == ["tutorial_01", *(f"main_{i:02d}" for i in range(1, 9))]
    assert payloads["work-calendar"] == checkpoint["ledger"] and checkpoint["ledger"][2][0] == 9
    return payloads, checkpoint["slotSHA256"]


def source_references(room, chapters):
    assets = room / "assets"
    references = {}
    for chapter in chapters:
        for row in chapter["commands"]:
            if not row.get("audioGuid"):
                continue
            path = assets / row["asset"]
            assert path.resolve().is_relative_to(assets.resolve()), path
            assert path.is_file() and row["frames"] > 0 and row["sampleRate"] > 0, path
            meta = json_file(path.with_name(path.name + ".azmeta"))
            assert meta["schemaVersion"] == 1 and meta["id"].replace("-", "") == row["audioGuid"], path
            assert row["row"] not in references, row
            references[row["row"]] = {"asset": row["asset"], "guid": row["audioGuid"], "sha256": digest(path)}
    assert len(references) == len({value["asset"] for value in references.values()}) == 494
    tracks = json_file(room / "music-receipt.json")["tracks"]
    assert len(tracks) == 43
    locked = [t for t in tracks if t["locked"]]
    track, = locked
    assert track["title"] == "Without You" and track["unlockChapter"] == "main_32"
    assert digest(assets / track["asset"]) == track["sha256"]
    return references, track


def parse_transcript(transcript, chapters, voice_ref):
    results = {}
    lookup = {chapter["group"]: chapter for chapter in chapters}
    for line in transcript.read_text(encoding="utf-8").splitlines():
        label, group, seconds, level, points, *extra = line.split("\t")
        summary = results.setdefault(label, {"chapters": []})
        item = {"gameSeconds": int(seconds), "level": int(level), "points": int(points)}
        if group == "final":
            track_count, story_pages, month_views = map(int, extra)
            summary.update(final=item, eligibleTracks=track_count, storyPages=story_pages, monthViews=month_views)
            continue
        rows = [int(value) for value in extra[0].split(",") if value]
        reference = lookup[group]
        permitted = {row["row"] for row in reference["commands"] if row.get("audioGuid")}
        assert rows and set(rows) <= permitted <= voice_ref.keys(), group
        if group == "tutorial_01":
            assert rows == [*TUTORIAL_ROWS, 80, 85, 86]
        elif group == "main_32":
            loop_rows = {row["row"] for row in reference["commands"] if row["command"] == "AddTextLoop"
                         and row.get("audioGuid")}
            assert loop_rows.intersection(rows) and [row for row in rows if row not in loop_rows] == sorted(permitted - loop_rows)
        else:
            assert rows == sorted(permitted), group
        item.update(group=group, unlockLevel=reference["unlockLevel"], voiceRows=rows)
        summary["chapters"].append(item)
    for label, first in (("fresh", 0), ("levelNine", 9)):
        summary = results[label]
        assert [row["group"] for row in summary["chapters"]] == [chapter["group"] for chapter in chapters[first:]]
        assert summary["final"]["level"] == 33 and (summary["eligibleTracks"], summary["storyPages"]) == (43, 6)
    return results


def verify(source, output):
    started = monotonic()
    room = source / "room"
    profile, initial_hashes = read_profile(source)
    program_path = source / "chapters.json"
    chapters = json_file(program_path)["chapters"]
    assert [chapter["group"] for chapter in chapters] == ["tutorial_01", *(f"main_{i:02d}" for i in range(1, 33))]
    receipt = json_file(room / "opening-story-room-receipt.json")
    deployed_story = room / "assets/pomodoro.lua"
    deployed_music = room / "assets/music.lua"
    assert digest(program_path) == receipt["chaptersSHA256"] and digest(deployed_story) == receipt["scriptSHA256"]
    voices, secret_track = source_references(room, chapters)
    output.mkdir()
    transcript = output / "events.tsv"
    probes = Path(__file__).resolve().with_name("mainline_rules_probe.lua")
    music_probe = probes.with_name("mainline_music_probe.lua")
    augmented_music = output / "music-state.lua"
    augmented_music.write_bytes(deployed_music.read_bytes() + b"\n" + music_probe.read_bytes())
    script = output / "story-state.lua"
    source_index = [{"group": c["group"], "unlockLevel": c["unlockLevel"],
                     "voices": [r["row"] for r in c["commands"] if r.get("audioGuid")]} for c in chapters]
    entry = (
        "\nlocal known = " + lua_value(source_index) + "\n"
        "assert(#known == #room_story_chapters)\n"
        "for i, chapter in ipairs(room_story_chapters) do\n"
        "  assert(chapter.group == known[i].group and chapter.unlockLevel == known[i].unlockLevel)\n"
        "  local count = 0\n"
        "  for _, row in ipairs(chapter.commands) do\n"
        "    if row.audioGuid then count = count + 1; assert(row.row == known[i].voices[count]) end\n"
        "  end\n"
        "  assert(count == #known[i].voices)\n"
        "end\n"
        "local eligible = assert(loadfile(" + lua_value(augmented_music.as_posix()) + ", 't', "
        "setmetatable({}, {__index = _G})))()\n"
        "local trace = assert(io.open(" + lua_value(transcript.as_posix()) + ", 'w'))\n"
        "math.randomseed(324)\n"
        "verifyStoryRules('fresh', {}, eligible, trace)\n"
        "verifyStoryRules('levelNine', " + lua_value(profile) + ", eligible, trace)\n"
        "assert(trace:close())\n"
    )
    script.write_bytes(deployed_story.read_bytes() + b"\n" + probes.read_bytes() + entry.encode("utf-8"))
    run(source / "runtime/bin/lua.dll", [script])
    results = parse_transcript(transcript, chapters, voices)
    assert read_profile(source)[1] == initial_hashes
    report = {
        "inputRun": source.name, "startingSlotSHA256": initial_hashes,
        "productionStorySHA256": digest(deployed_story), "productionMusicSHA256": digest(deployed_music),
        "chaptersSHA256": digest(program_path), "registeredChapters": len(chapters), "mainChapters": len(chapters) - 1,
        "voiceReferences": voices, "lockedMusicTrack": secret_track["uuid"], "runs": results,
        "workCalendarInput": "Fixture local clock crosses 2026-12-31 and 2027-01-01 in one counted session",
        "saveDestination": "In-memory host fixtures; the original Player slots were only read",
        "wallSeconds": monotonic() - started,
    }
    assert report["wallSeconds"] <= 60
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Verified {len(chapters) - 1} main chapters and {len(voices)} voice references in "
          f"{report['wallSeconds']:.3f} s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    verify(args.source.resolve(), args.output.resolve())
