"""Assemble smalltalk_04 and its existing story-gated cicada ambience in the normal room."""
import argparse
from pathlib import Path
import re
import shutil
import tempfile

from tools.npr_room.birthday_story_room import compile_spoken_chapter
from tools.npr_room.build_story_signal_room import compile_signals, load
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media
from tools.npr_room.story_chapters import lua_value

GROUP = "smalltalk_04"
AWARD = "SMALL_TALK_CHICADA"


def stage(source, catalog, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected an independent room")
    locks = catalog / "source-lock"
    inventory = locks / "story-inventory.json"
    story = load(inventory)
    base = load(room / "smalltalk-penguin-receipt.json")
    if base["storySHA256"] != digest(inventory):
        raise ValueError("Different story revision")
    chapter, media = compile_spoken_chapter(story, load(catalog / "audio-catalog/audio-catalog.json")["slots"],
        load(catalog / "audio-playback/native-audio-report.json")["files"], GROUP, 23, 6, episode=4)
    group, = [g for g in story["groups"] if g["ID"] == GROUP]
    rule = load(locks / "unlock-catalog.json")["environment"]["Chicada"]
    achievement = source / "Assets/Scripts/Assembly-CSharp/AchievementService.cs"
    if (group["UnlockStoryEpisode"] != "main_13" or rule["scenario"] != GROUP or
        not re.search(r"case 4:\s*ProceedOnlyOnce\(AchievementCategory\.SMALL_TALK_CHICADA\)", achievement.read_text(encoding="utf-8-sig"))):
        raise ValueError("Different original completion conditions")
    controller = load(locks / "animation-graph.json")
    if digest(source / controller["source"]) != controller["sourceSHA256"]:
        raise ValueError("Different original motion controller")
    with tempfile.TemporaryDirectory(dir=output.parent) as parent:
        project = Path(parent) / "room"
        shutil.copytree(room, project, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        assets = project / "assets"
        graph = assets / "heroine/humanoid-motion.json"
        body = load(graph)
        durations = load(room / "opening-body-receipt.json")["motions"]
        body, route, bindings = compile_signals(body, controller, load(locks / "opening-body-motions.json"), durations,
                                               route_name="smalltalk-cicada", motion_numbers=("0","3","12"))
        selected = {entry["name"] for entry in bindings.values()}
        loops = {s["clip"]: s.get("loop",True) for s in body["states"] if s["name"].startswith("story-")}
        for state in body["states"]:
            if state["name"] in selected:
                state["loop"] = loops[state["clip"]]
        write(graph,body)
        stage_live_audio_media(source,[m for m in media if not (assets/m["asset"]).exists()],assets)
        ambient, = [r for r in load(room/"ambient-receipt.json")["sounds"] if r["id"]==15]
        script = assets / "pomodoro.lua"
        lines = script.read_text(encoding="utf-8").splitlines(keepends=True)
        index, = [i for i,l in enumerate(lines) if l.startswith("local smalltalk_config = ")]
        if 'smalltalk_config.routes.smalltalk_04' in "".join(lines):
            raise ValueError("Cicada chapter already installed")
        lines.insert(index+1, "\n".join(("table.insert(smalltalk_config.chapters, "+lua_value(chapter)+")",
            "smalltalk_config.routes.smalltalk_04 = "+lua_value(route),
            'smalltalk_config.awards = smalltalk_config.awards or {smalltalk_01="SMALL_TALK_HEATSTROKE"}',
            'smalltalk_config.awards.smalltalk_04 = "SMALL_TALK_CHICADA"', "")))
        script.write_text("".join(lines),encoding="utf-8",newline="\n")
        clips = [dict(row=r["row"],asset=m["asset"],sha256=m["sha256"]) for r,m in zip(chapter["commands"],media,strict=True)]
        write(project/"cicada-story-receipt.json", dict(group=GROUP,storySHA256=digest(inventory),award=AWARD,
              achievementSourceSHA256=digest(achievement),rows=story["commandsByGroup"][GROUP],clips=clips,
              ambientId=15,ambientUuid=ambient["uuid"],ambientSHA256=digest(assets/ambient["asset"]),
              route=route,intervalSeconds=base["intervalSeconds"]))
        publish_directory(project,output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("source","catalog","room","output"):
        cli.add_argument("--"+field,type=Path,required=True)
    stage(**vars(cli.parse_args()))
