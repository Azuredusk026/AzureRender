"""Assemble the original opening story in the room's normal entry scene."""

import argparse
import json
import math
import os
import re
from pathlib import Path
import shutil
import tempfile
from uuid import UUID

from tools.npr_room.build_music_room import MUSIC_SOURCE_PREFIX, music_config, playlist_with_story_unlocks, stage_music_sources
from tools.npr_room.build_work_calendar import integrate_calendar, replace_calendar_module
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_sprites import stage_images, tile_panel
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_language import FIELDS, calendar_config, calendar_strings
from tools.npr_room.story_chapters import lua_value, main_chapters, translations
from tools.npr_room.story_lua_layout import encode_story_chapters


EXAMPLE = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
DIALOGUE_IMAGES = (
    ("b2bf37acb7635b9468b62b6f5ec50460", "story-comment.png"),
    ("999f069853b68144db3072777263b793", "story-bottom.png"),
    ("8cabc80d7f5160942b57a625cbaca358", "story-choice.png"),
    ("7aebf365434972246bfc5d6dc7ecb267", "story-choice-hover.png"),
)
PREFIX = "opening-story-"
SKIP_LABELS = dict(zip(FIELDS, ("スキップ", "Skip", "跳过", "略過", "Pular", "건너뛰기", "Пропустить"), strict=True))
SOURCES = (
    ("opening-story-voice", "azure.audio-source", {"volume": .5}),
    ("opening-story-music", "azure.audio-source", {"volume": 0, "loop": True}),
    ("opening-story-noise", "azure.screen-noise", {}),
)


def configuration(room, chapters, inventory):
    story = json.loads(chapters.read_bytes())
    dialogue = json.loads((room / "opening-dialogue-receipt.json").read_bytes())
    if dialogue["sourceSHA256"] != digest(chapters) or story["sourceSHA256"]["inventory"] != digest(inventory):
        raise ValueError("The opening story and localized dialogue must share the same source")
    titles = {row["arguments"][0] for chapter in story["chapters"] for row in chapter["commands"]
              if row["command"] in ("PlayBGM", "TalkLogOnlyPlayBGM")}
    titles.update(row["track"] for chapter in story["chapters"] for row in chapter["commands"]
                  if row["command"] == "ChangeVolumeBGM")
    playlist = json.loads((room / "music-receipt.json").read_bytes())["tracks"]
    direction_music = story.get("directionMusic", {})
    tracks = {}
    for title in sorted(titles):
        candidates = [track for track in playlist if track["title"] == title]
        if not candidates:
            clip = direction_music.get(title)
            if not clip:
                raise ValueError(f"No registered music for story cue: {title}")
            tracks[title] = "assets:/" + clip["asset"]
            continue
        track, = candidates
        if digest(room / "assets" / track["asset"]) != track["sha256"]:
            raise ValueError(f"Original music asset differs: {title}")
        tracks[title] = "assets:/" + track["asset"]
    for asset, expected in dialogue["voiceSHA256"].items():
        if digest(room / "assets" / asset) != expected:
            raise ValueError(f"Original voice asset differs: {asset}")
    catalog = json.loads(inventory.read_bytes())
    strings = {row["ID"]: row for row in catalog["localization"]}
    labels = {key: translations(strings[label]) for key, label in
              (("log", "ui_story_title"), ("auto-label", "ui_scenario_auto"), ("speaker-name", "heroine_name"))}
    labels["auto-active"] = labels["auto-label"]
    ambient = {}
    if story.get("ambientIDs"):
        ambient_catalog = json.loads((room / "ambient-receipt.json").read_bytes())
        if ambient_catalog["enumSHA256"] != story["ambientEnumSHA256"]:
            raise ValueError("The chapter and room ambient enums differ")
        sounds = {sound["id"]: sound for sound in ambient_catalog["sounds"]}
        for name, identity in story["ambientIDs"].items():
            clip = sounds[identity]
            if digest(room / "assets" / clip["asset"]) != clip["sha256"]:
                raise ValueError(f"Original ambient asset differs: {name}")
            ambient[name] = "assets:/" + clip["asset"]
    config = {}
    if ambient:
        config["opening_ambient"] = ambient
    labels["skip"] = SKIP_LABELS
    config.update(room_story_chapters=story["chapters"], opening_tracks=tracks, opening_tags=list(FIELDS),
                  opening_labels=labels)
    last_episode = max(int(group["EpisodeNumber"]) for group in catalog["groups"] if int(group["Scenario"]) == 1)
    config["room_main_groups"] = main_chapters(catalog["groups"], min(last_episode, 32))[1:]
    return config


def actions(count):
    controls = ["start", "log", "next", "auto", "heroine", "skip", *(f"option-{i}" for i in range(1, 5)),
                *(f"replay-{i}" for i in range(1, count + 1))]
    if count > 6:
        controls.extend(("log-previous", "log-next"))
    return {PREFIX + control: [] for control in controls}


def markup(base, count=2):
    style, controls = (EXAMPLE / "story-player.rml").read_text(encoding="utf-8").split("</style>", 1)
    controls = controls.replace('<span id="opening-story-line">',
                                '<img id="opening-story-normal-band" src="story-comment.png"/>'
                                '<div id="opening-story-main-offset" style="display: none;"></div>'
                                '<span id="opening-story-line">')
    if count > 2:
        last = next(line for line in controls.splitlines() if 'id="opening-story-replay-2"' in line)
        entries = [last.replace("replay-2", f"replay-{i}") for i in range(2, count + 1)]
        if count > 6:
            for action, label in (("log-previous", "◀"), ("log-next", "▶")):
                entries.append(f'<button id="opening-story-{action}" class="opening-story-button" '
                               f'data-action="opening-story-{action}">{label}</button>')
        controls = controls.replace(last, "\n".join(entries))
    room_style, room_controls = (EXAMPLE / "story-room.rml").read_text(encoding="utf-8").split("</style>", 1)
    if base.count("</style>") != 1 or base.count("</body>") != 1 or PREFIX in base:
        raise ValueError("Expected a room document without opening controls")
    # The language menu is usable throughout a chapter. Keep it outside the room HUD.
    language = ""
    toggle, panel = '<button id="room-language-toggle"', '<div id="room-language-panel"'
    if toggle in base or panel in base:
        language_start = base.index(toggle)
        panel_start = base.index(panel, language_start)
        language_end = base.index("</div>", panel_start) + len("</div>")
        language = base[language_start:language_end]
        base = base[:language_start] + base[language_end:]
    base = base.replace("<body>", '<body>\n<div id="opening-room-facilities">')
    return base.replace("</style>", style + room_style + "</style>").replace(
        "</body>", "</div>\n" + language + room_controls + controls + "</body>")


def credit_animations(config):
    cards = config.get("cards") if isinstance(config, dict) else None
    if not isinstance(cards, list) or not cards or any(not isinstance(card, str) or not card.strip() for card in cards):
        raise ValueError("Ending credits require nonempty credit cards")
    seconds = [config.get(key) for key in ("fadeIn", "hold", "fadeOut", "gap")]
    if (any(type(value) not in (float, int) or not math.isfinite(value) or value < 0 for value in seconds)
            or seconds[0] == 0 or seconds[2] == 0):
        raise ValueError("Invalid credit card timing")
    duration = sum(seconds)
    fade_in, hold, fade_out, _ = [value * 100 / duration for value in seconds]
    animations = []
    for item in ("odd", "even"):
        name = f"story-ending-{item}"
        animations.append(f"#story-ending-credits.{name} #story-ending-credit "
                          f"{{ animation: {duration:.9g}s linear {name}; }}")
        animations.append(f"@keyframes {name} {{ 0% {{ opacity: 0; }} {fade_in:.9g}%, "
                          f"{fade_in + hold:.9g}% {{ opacity: 1; }} "
                          f"{fade_in + hold + fade_out:.9g}%, 100% {{ opacity: 0; }} }}")
    return animations


def ending_markup(base, chapters, config):
    commands = [row for chapter in chapters for row in chapter["commands"]
                if row["command"] in ("BlackFadeOut", "StartEndCredits", "FinishEndCredits")]
    if not commands and config is None:
        return base
    uses_credits = config is not None or any(row["command"] != "BlackFadeOut" for row in commands)
    animations = credit_animations(config) if uses_credits else []
    style, controls = (EXAMPLE / "story-ending.rml").read_text(encoding="utf-8").split("</style>", 1)
    if base.count("</style>") != 1 or base.count("</body>") != 1 or 'id="story-ending-veil"' in base:
        raise ValueError("Expected a room document without ending controls")
    for row in commands:
        if row["command"] == "BlackFadeOut" and row["seconds"] > 0:
            name = f"story-ending-fade-{row['row']}"
            animations.append(f"#story-ending-veil.{name} {{ animation: {row['seconds']:.9g}s linear {name}; }}")
            animations.append(f"@keyframes {name} {{ from {{ opacity: 0; }} to {{ opacity: 1; }} }}")
    return base.replace("</style>", style + "\n".join(animations) + "\n</style>").replace(
        "</body>", controls + "</body>")


def scene_sound_sources(chapters):
    rows = dict.fromkeys(row["row"] for chapter in chapters for row in chapter["commands"]
                         if row["command"] == "PlaySE")
    return [(f"story-se-{row}", "azure.audio-source", {"volume": 1}) for row in rows]


def scene_cue_markup(base, chapters):
    if not any(row["command"] in ("ScreenSharing_1_Play", "ScreenSharing_1_End")
               for chapter in chapters for row in chapter["commands"]):
        return base
    if base.count("</style>") != 1 or base.count("</body>") != 1 or 'id="story-screen-sharing"' in base:
        raise ValueError("Expected a room document without a story screen-sharing panel")
    style, controls = (EXAMPLE / "story-scene-cues.rml").read_text(encoding="utf-8").split("</style>", 1)
    return base.replace("</style>", style + "</style>").replace("</body>", controls + "</body>")


def stage_scene_sounds(assets, source, story):
    expected = {row["sceneSoundGuid"]: row["soundAsset"] for chapter in story["chapters"]
                for row in chapter["commands"] if row["command"] == "PlaySE"}
    registered = {}
    for clip in story.get("sceneSounds", []):
        guid = clip["guid"]
        if guid in registered or expected.get(guid) != clip["asset"]:
            raise ValueError(f"Unexpected story sound registration: {guid}")
        if source is None:
            raise ValueError("Story sound registration requires --sound-source")
        root = source.resolve(strict=True)
        payload = (root / clip["source"]).resolve(strict=True)
        identity = str(UUID(guid))
        relative = f"story-se/{identity}.ogg"
        if (clip["asset"] != relative or not payload.is_relative_to(root / "Assets")
                or payload.suffix.lower() != ".ogg" or digest(payload) != clip["sha256"]):
            raise ValueError(f"Story sound identity differs: {guid}")
        destination = assets / relative
        sidecar = destination.with_suffix(".ogg.azmeta")
        if destination.exists() or sidecar.exists():
            raise ValueError(f"Story sound destination is already registered: {relative}")
        destination.parent.mkdir(exist_ok=True)
        shutil.copyfile(payload, destination)
        write(sidecar, {"schemaVersion": 1, "id": identity, "settings": {"retainSourceSnapshot": False}})
        registered[guid] = clip["sha256"]
    if registered.keys() != expected.keys():
        raise ValueError("Story sound media is missing from the chapter inventory")
    return registered


def stage_direction_music(assets, source, direction_music, tracks):
    registered = {}
    for title, clip in direction_music.items():
        identity = str(UUID(clip["guid"]))
        relative = f"story-music/{identity}.ogg"
        if clip["asset"] != relative:
            raise ValueError(f"Invalid direction music asset path: {title}")
        if tracks[title] != "assets:/" + relative:
            continue
        if source is None:
            raise ValueError("Direction music registration requires --sound-source")
        root = source.resolve(strict=True)
        payload = (root / clip["source"]).resolve(strict=True)
        if (not payload.is_relative_to(root / "Assets") or payload.suffix.lower() != ".ogg"
                or digest(payload) != clip["sha256"]):
            raise ValueError(f"Direction music identity differs: {title}")
        destination = assets / relative
        sidecar = destination.with_suffix(".ogg.azmeta")
        if destination.exists() or sidecar.exists():
            raise ValueError(f"Direction music is already registered: {title}")
        destination.parent.mkdir(exist_ok=True)
        shutil.copyfile(payload, destination)
        write(sidecar, {"schemaVersion": 1, "id": identity, "settings": {"retainSourceSnapshot": False}})
        registered[title] = clip["sha256"]
    return registered


def stage(room, output, chapters, inventory, credits=None, sound_source=None, noise_timeline=None):
    config = configuration(room, chapters, inventory)
    story = json.loads(chapters.read_bytes())
    if credits is not None:
        config["opening_end_credits"] = json.loads(credits.read_bytes())
    descriptor = json.loads((room / "project.azureproject").read_bytes())
    count = len(config["room_story_chapters"])
    bindings = actions(count)
    if descriptor["runtime"]["input"].keys() & bindings.keys():
        raise ValueError("The room already has opening actions")
    descriptor["runtime"]["input"].update(bindings)
    level = json.loads((room / "assets/room.azurelevel").read_bytes())
    playlist_sources = [node["id"] for node in level["nodes"] if node["id"].startswith(MUSIC_SOURCE_PREFIX)
                        and "azure.audio-source" in node["components"]]
    playlist = None
    if story.get("directionMusic") and not playlist_sources:
        playlist = playlist_with_story_unlocks(json.loads((room / "music-receipt.json").read_bytes()))
        for item in playlist["tracks"]:
            if digest(room / "assets" / item["asset"]) != item["sha256"]:
                raise ValueError(f"Original music asset differs: {item['title']}")
        legacy_music = music_config(playlist, library=True) + stage_music_sources(level, playlist["tracks"])
        playlist_sources = [node["id"] for node in level["nodes"] if node["id"].startswith(MUSIC_SOURCE_PREFIX)]
    if playlist_sources:
        config["opening_room_music_sources"] = playlist_sources
    sources = list(SOURCES)
    has_instability = any(row["command"] == "DirectionAdjustAllUnstable"
                          for chapter in config["room_story_chapters"] for row in chapter["commands"])
    if has_instability:
        if noise_timeline is None:
            raise ValueError("Group instability requires the registered --noise-timeline")
        config["opening_unstable_enabled"] = True
        sources = [(name, kind, dict(data, instabilityTimeline="assets:/opening-noise-timeline.png")
                    if kind == "azure.screen-noise" else data) for name, kind, data in sources]
    sources.extend(scene_sound_sources(config["room_story_chapters"]))
    if any(row["command"] == "CameraStop_1" for chapter in config["room_story_chapters"] for row in chapter["commands"]):
        sources.append(("opening-story-frame-hold", "azure.screen-frame-hold", {}))
    for chapter in config["room_story_chapters"]:
        for row in chapter["commands"]:
            if row["command"] == "PlayAmbientBGM":
                sources.append((f"story-ambient-{row['row']}", "azure.audio-source", {"volume": 0, "loop": True}))
    if {node["id"] for node in level["nodes"]} & {name for name, _, _ in sources}:
        raise ValueError("The room already has opening sources")
    level["nodes"].extend({"id": name, "components": {kind: {"type": kind, "version": 1, "data": data}}}
                          for name, kind, data in sources)
    timer = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    document = (room / "assets/timer.rml").read_text(encoding="utf-8")
    if 'id="work-calendar"' in document:
        timer = replace_calendar_module(timer, (EXAMPLE / "work-calendar.lua").read_text(encoding="utf-8"))
    else:
        labels = calendar_strings(json.loads(inventory.read_bytes())["localization"])
        timer, document = integrate_calendar(descriptor, document, timer, EXAMPLE, calendar_config(labels))
    marker = 'local slot = "pomodoro-settings"\n'
    if timer.count(marker) != 1 or "local room_language_config =" not in timer or "local timer_voice_program =" not in timer:
        raise ValueError("The opening story requires the localized timer and room voices")
    # The normal timer and the work-choice controller share the work/break API.
    prefix = timer.split(marker)[0]
    choice = (EXAMPLE / "work-choice.lua").read_text(encoding="utf-8").rstrip()
    prefix, replacements = re.subn(r"^function new_work_choice\([^\n]*\).*?^end$", lambda _: choice, prefix,
                            flags=re.MULTILINE | re.DOTALL)
    if replacements != 1:
        raise ValueError("Expected one room work-choice controller")
    prefix = prefix.encode("utf-8")
    story_markup = markup(document, count)
    content = ending_markup(story_markup, config["room_story_chapters"], config.get("opening_end_credits"))
    if content != story_markup:
        config.setdefault("opening_end_credits", {})
    content = scene_cue_markup(content, config["room_story_chapters"])
    lua = "\n".join(encode_story_chapters(value) if name == "room_story_chapters" else f"local {name} = {lua_value(value)}"
                    for name, value in config.items()).encode()
    factory = b'''
local function new_room_opening(roomLanguage, level)
    if work_reward_config then
        work_reward_config.readMainEpisode = function() return completed_room_main_episode(self, room_main_groups) end
    end
    return new_story_room(self, room_story_chapters, opening_tracks, opening_caption_speeds, opening_labels,
        function() return roomLanguage:text(opening_tags) end, level)
end
'''
    script = b"\n".join((prefix, lua, (room / "assets/opening-dialogue-program.lua").read_bytes(),
                         *((EXAMPLE / file).read_bytes() for file in ("story-progress.lua", "story-reader.lua",
                           "story-player.lua", "story-music.lua", "story-noise.lua", "story-ambient.lua",
                           "story-ending.lua", "story-frame-hold.lua", "story-scene-cues.lua", "story-room.lua")), factory,
                         (EXAMPLE / "pomodoro.lua").read_bytes()))
    with tempfile.TemporaryDirectory(prefix="story-room-", dir=output.parent) as parent:
        project = Path(parent) / "project"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        sounds = stage_scene_sounds(assets, sound_source, story)
        music = stage_direction_music(assets, sound_source, story.get("directionMusic", {}), config["opening_tracks"])
        if has_instability:
            from PIL import Image
            raw_timeline = noise_timeline.read_bytes()
            if len(raw_timeline) != 64 * 4:
                raise ValueError("The noise instability timeline requires 64 RGBA samples")
            Image.frombytes("RGBA", (64, 1), raw_timeline).save(assets / "opening-noise-timeline.png")
        for receipt in room.glob("*-receipt.json"):
            shutil.copyfile(receipt, project / receipt.name)
        if playlist is not None:
            (assets / "music.lua").write_text(legacy_music + (EXAMPLE / "music.lua").read_text(encoding="utf-8"),
                                              encoding="utf-8", newline="\n")
            write(project / "music-receipt.json", playlist)
        write(project / "project.azureproject", descriptor)
        write(assets / "room.azurelevel", level)
        (assets / "pomodoro.lua").write_bytes(script)
        (assets / "timer.rml").write_text(content, encoding="utf-8", newline="\n")
        images = stage_images(assets, inventory, DIALOGUE_IMAGES)
        tile_panel(assets, inventory, images, "story-bottom.png", "story-bottom-tiled.png", 1920, 308)
        report = {"schemaVersion": 1, "dialogueImages": images, "chaptersSHA256": digest(chapters), "inventorySHA256": digest(inventory),
                  "startupScene": descriptor["startupScene"], "roomScene": "assets:/room.azurelevel",
                  "levelSHA256": digest(assets / "room.azurelevel"), "scriptSHA256": digest(assets / "pomodoro.lua"),
                  "documentSHA256": digest(assets / "timer.rml"), "tracks": config["opening_tracks"]}
        if sounds:
            report["sceneSoundSHA256"] = sounds
        if music:
            report["directionMusicSHA256"] = music
        if has_instability:
            report["noiseTimelineSourceSHA256"] = digest(noise_timeline)
            report["noiseTimelineAssetSHA256"] = digest(assets / "opening-noise-timeline.png")
        write(project / "opening-story-room-receipt.json", report)
        publish_directory(project, output)
    return report


STORY_MODULES = {
    "reader": ("story-reader.lua", "function new_room_story(driver, progress)\n", r"^function new_story_player\("),
    "dialogue": ("story-dialogue.lua", "function new_story_dialogue(host, speeds, currentLanguage)\n",
                 r"^function (?:completed_room_main_episode|new_story_progress)\("),
}


def refresh_story_module(room, module):
    descriptor = json.loads((room / "project.azureproject").read_bytes())
    mounts = [mount["path"] for mount in descriptor["mounts"] if mount["name"] == "assets"]
    if mounts != ["assets"]:
        raise ValueError("The story controller requires the room assets mount")
    if not {"opening-story-start", "opening-story-option-1"} <= descriptor["runtime"]["input"].keys():
        raise ValueError("The room is missing story input actions")
    assets = room / "assets"
    scene = json.loads((assets / "room.azurelevel").read_bytes())
    nodes = [node for node in scene["nodes"] if node["id"] == "room-timer"]
    if len(nodes) != 1 or nodes[0]["components"]["azure.script"]["data"]["asset"] != "assets:/pomodoro.lua":
        raise ValueError("The room is missing its story controller binding")

    controller = assets / "pomodoro.lua"
    resource_id = json.loads(controller.with_suffix(".lua.azmeta").read_bytes())["id"]
    before = digest(controller)
    program = controller.read_text(encoding="utf-8")
    source, start_marker, following = STORY_MODULES[module]
    prefix, start, rest = program.partition(start_marker)
    suffix = re.search(following, rest, re.MULTILINE)
    if not start or not suffix or program.count(start_marker) != 1:
        raise ValueError(f"The integrated room requires one complete story {module} module")
    replacement = (EXAMPLE / source).read_text(encoding="utf-8").rstrip()
    updated = prefix + replacement + "\n\n" + rest[suffix.start():]
    if updated != program:
        with tempfile.TemporaryDirectory(prefix="story-reader-refresh-", dir=assets) as folder:
            staged = Path(folder) / controller.name
            staged.write_text(updated, encoding="utf-8", newline="\n")
            os.replace(staged, controller)
    return {"controller": "assets:/pomodoro.lua", "resourceId": resource_id,
            "previousSHA256": before, "controllerSHA256": digest(controller)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--room", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--output", type=Path)
    mode.add_argument("--refresh-reader", dest="refresh_module", action="store_const", const="reader")
    mode.add_argument("--refresh-dialogue", dest="refresh_module", action="store_const", const="dialogue")
    parser.add_argument("--chapters", type=Path)
    parser.add_argument("--inventory", type=Path)
    parser.add_argument("--ending-credits", type=Path)
    parser.add_argument("--sound-source", type=Path)
    parser.add_argument("--noise-timeline", type=Path)
    args = parser.parse_args()
    if args.refresh_module is not None:
        if any(value is not None for value in
               (args.chapters, args.inventory, args.ending_credits, args.sound_source, args.noise_timeline)):
            parser.error("Refresh commands use the room's existing story configuration")
        result = refresh_story_module(args.room, args.refresh_module)
    else:
        if args.chapters is None or args.inventory is None:
            parser.error("--output requires --chapters and --inventory")
        result = stage(args.room, args.output, args.chapters, args.inventory, args.ending_credits, args.sound_source,
                       args.noise_timeline)
    print(json.dumps(result))


if __name__ == "__main__":
    main()
