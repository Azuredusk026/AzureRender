"""Assemble the original player birthday event in a private localized room."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.build_voice_room import spoken_line, voice_source_index
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media
from tools.npr_room.story_body_sources import OPENING_ROUTES
from tools.npr_room.story_chapters import lua_value, motion_commands

GROUP = "event_player_happybirthday_001"
EXAMPLES = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"


def compile_spoken_chapter(story, catalog, native, identity, category, count, *, episode=1, motion_code=None):
    group, = (item for item in story["groups"] if item["ID"] == identity)
    if (int(group["Scenario"]), int(group["EpisodeNumber"]), int(group["UnlockLevel"])) != (category, episode, 0):
        raise ValueError(f"Unexpected episode for {identity}")
    localized = {item["ID"]: item for item in story["localization"]}
    voices = voice_source_index(catalog)
    commands, media = [], []
    for position in story["commandsByGroup"][identity]:
        row = story["commands"][position]
        if row["ScenarioGroupID"] != identity:
            raise ValueError(f"Different group at row {position}")
        if row["Command"] == motion_code:
            commands.extend(motion_commands(row, position))
            continue
        if row["Command"] != "0":
            raise ValueError(f"Unexpected spoken story command at {position}")
        line, clip = spoken_line(row, localized[row["LocalizationID"]], voices, native, identity)
        commands.append(dict(line, row=position, id=row["ID"], command="Text"))
        media.append(clip)
    if len(media) != count or len({clip["guid"] for clip in media}) != count:
        raise ValueError(f"Expected {count} distinct spoken lines in {identity}")
    return dict(group=identity, category=category, episode=episode, unlockLevel=0, commands=commands), media


def install(room, output, source, inventory, catalog, native):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh destination outside the input room")
    fingerprint = digest(inventory)
    if json.loads((room / "birthday-receipt.json").read_bytes())["storySHA256"] != fingerprint:
        raise ValueError("Expected a birthday profile using this story inventory")
    chapter, clips = compile_spoken_chapter(json.loads(inventory.read_bytes()), json.loads(catalog.read_bytes())["slots"],
                                            json.loads(native.read_bytes())["files"], GROUP, 103, 7)
    states = {str(line["bodyMotion"]): "story-" + OPENING_ROUTES[line["bodyMotion"]][0]
              for line in chapter["commands"] if line["bodyMotion"] >= 0}
    graph = json.loads((room / "assets/heroine/humanoid-motion.json").read_bytes())
    if not set(states.values()) <= {state["name"] for state in graph["states"]}:
        raise ValueError("The prepared room is missing birthday body motions")
    program = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    timer_anchor = 'local slot = "pomodoro-settings"'
    if program.count(timer_anchor) != 1 or "local birthday_story_config =" in program:
        raise ValueError("Expected a localized timer without a birthday event")
    prefix, _, timer = program.partition(timer_anchor)
    canonical = (EXAMPLES / "pomodoro.lua").read_text(encoding="utf-8")
    # Upgrade the verified birthday profile controller, or retain a newer assembled controller with the event hooks.
    if "birthdayStory = new_birthday_story(" not in timer:
        if digest(room / "assets/pomodoro.lua") != "e55865e468a82ab1e0eee78bc8286dcd9232580b5e2289b7f738c7a4a99495dc":
            raise ValueError("Assemble this room with the birthday-aware timer controller")
        timer = canonical
    else:
        timer = timer_anchor + timer
    body = "" if "function new_story_body(" in prefix else (EXAMPLES / "story-body.lua").read_text(encoding="utf-8")
    config = "local birthday_story_config = " + lua_value(dict(chapter=chapter, states=states))
    event = (EXAMPLES / "birthday-story.lua").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="birthday-event-", dir=output.parent) as temporary:
        project = Path(temporary) / "room"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        for item in room.glob("*-receipt.json"):
            shutil.copyfile(item, project / item.name)
        shutil.copyfile(room / "project.azureproject", project / "project.azureproject")
        stage_live_audio_media(source, clips, assets)
        (assets / "pomodoro.lua").write_text("\n".join((prefix, body, event, config, timer)), encoding="utf-8", newline="\n")
        write(project / "birthday-story-receipt.json", dict(group=GROUP, storySHA256=fingerprint,
              clips=[dict(row=row["row"], id=row["id"], asset=clip["asset"], sha256=clip["sha256"],
                          bodyMotion=row["bodyMotion"], seconds=row["frames"] / row["sampleRate"])
                     for row, clip in zip(chapter["commands"], clips)]))
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output", "source", "inventory", "catalog", "native"):
        cli.add_argument("--" + name, type=Path, required=True)
    install(**vars(cli.parse_args()))
