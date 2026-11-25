"""Install smalltalk_07 using its original lottery rule and the room's existing hand-press motion."""
import argparse
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.birthday_story_room import compile_spoken_chapter
from tools.npr_room.build_story_signal_room import load
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media
from tools.npr_room.story_chapters import lua_value

GROUP = "smalltalk_07"


def stage(source, catalog, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh destination outside the current room")
    inventory = catalog / "source-lock/story-inventory.json"
    story = load(inventory)
    base = load(room / "cicada-story-receipt.json")
    if digest(inventory) != base["storySHA256"]:
        raise ValueError("The room and story inventory use different source revisions")
    group, = (entry for entry in story["groups"] if entry["ID"] == GROUP)
    if (group["UnlockStoryEpisode"], group["PlayTiming"], group["ContentType"],
        group["Arg1"], group["Arg2"]) != ("smalltalk_03", "Break", "None", "25", "5"):
        raise ValueError("Unexpected original seventh-episode selection rule")
    chapter, media = compile_spoken_chapter(
        story, load(catalog / "audio-catalog/audio-catalog.json")["slots"],
        load(catalog / "audio-playback/native-audio-report.json")["files"], GROUP, 23, 6, episode=7,
    )
    graph = room / "assets/heroine/humanoid-motion.json"
    body = load(graph)
    motions = {str(line["bodyMotion"]) for line in chapter["commands"] if line["bodyMotion"] >= 0}
    route = base["route"]
    if (motions != {"0", "3"} or route["entry"] not in {state["name"] for state in body["states"]}
        or any(route["signals"].get(code) not in body["signals"] for code in motions)):
        raise ValueError("Room is missing the original base and hand-press signals")
    script = room / "assets/pomodoro.lua"
    lines = script.read_text(encoding="utf-8").splitlines(keepends=True)
    anchor, = [i for i, line in enumerate(lines) if line.startswith("smalltalk_config.routes.smalltalk_04 = ")]
    if any(line.startswith("smalltalk_config.routes.smalltalk_07 = ") for line in lines):
        raise ValueError("Seventh small talk already present")
    lines.insert(anchor + 1, "table.insert(smalltalk_config.chapters, " + lua_value(chapter) + ")\n"
                 "smalltalk_config.routes.smalltalk_07 = smalltalk_config.routes.smalltalk_04\n")

    with tempfile.TemporaryDirectory(dir=output.parent) as parent:
        project = Path(parent) / "room"
        shutil.copytree(room, project, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        assets = project / "assets"
        stage_live_audio_media(source, [clip for clip in media if not (assets / clip["asset"]).exists()], assets)
        clips = []
        for row, clip in zip(chapter["commands"], media, strict=True):
            if digest(assets / clip["asset"]) != clip["sha256"]:
                raise ValueError(f"Room audio differs from the accepted source at row {row['row']}")
            clips.append(dict(row=row["row"], id=row["id"], asset=clip["asset"], sha256=clip["sha256"]))
        (assets / "pomodoro.lua").write_text("".join(lines), encoding="utf-8", newline="\n")
        write(project / "smalltalk-seven-receipt.json", dict(
            group=GROUP, prerequisite=group["UnlockStoryEpisode"], thresholds=[25, 5],
            storySHA256=base["storySHA256"], rows=story["commandsByGroup"][GROUP], clips=clips,
            graphSHA256=digest(graph), route=route, activeMotionCodes=sorted(motions),
            previousControllerSHA256=digest(script), intervalSeconds=base["intervalSeconds"],
        ))
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "catalog", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    stage(**vars(cli.parse_args()))
