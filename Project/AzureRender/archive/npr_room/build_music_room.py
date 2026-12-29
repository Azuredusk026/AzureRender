"""Stage the Recovery Windows music library and room controls."""

import argparse
from copy import deepcopy
import json
import os
from pathlib import Path
import re
import shutil
from uuid import UUID

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import activate_room_control, stage_live_audio_media
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.skinned_mesh_export import UnityScene


MUSIC_MASTER = "Assets/App/BulbulAssets/MasterData/ScriptableObjects/MusicMaster.asset"
MUSIC_ACTIONS = ("toggle", "play", "previous", "next", "repeat", "shuffle", "quiet", "loud", "mute", "list",
                 "page-prev", "page-next")
MUSIC_SELECTIONS = tuple(f"select-{row}" for row in range(1, 7))
ROOM_MUSIC_CATALOG = "room-music-catalog.lua"
STORY_UNLOCKS = {"428d0ecc-81d7-1c75-09bf-0970e0608b5f": "main_32"}
GAIN_FADE_MS = 200
MUSIC_SOURCE_PREFIX = "room-music-source-"
SIZE_TAG = re.compile(r"</?size(?:=[\d.]+%?)?>", re.IGNORECASE)


def music_catalog(source, audio_catalog, audio_probe):
    master = source / MUSIC_MASTER
    slots = json.loads(audio_catalog.read_bytes())["slots"]
    playback = json.loads(audio_probe.read_bytes())["files"]
    tracks = []
    seen = set()
    for row in UnityScene(master).read(11400000)["AudioCollection"]:
        clip = row["AudioClip"]
        guid = UUID(clip["guid"]).hex
        uuid = str(UUID(row["UUID"]))
        if clip["fileID"] != 8300000 or clip["type"] != 3 or uuid in seen:
            raise ValueError(f"Invalid music reference identity: {uuid}")
        seen.add(uuid)
        entry = slots[guid]
        if Path(entry["source"]).suffix.lower() != ".ogg":
            raise ValueError(f"Expected original Windows music container: {uuid}")
        samples = playback[entry["sha256"] + ".ogg"]
        frames, sample_rate = samples["frames"], samples["sampleRate"]
        if frames <= 0 or sample_rate <= 0:
            raise ValueError(f"Invalid original music duration: {uuid}")
        title, credit = row["Title"], row["Credit"]
        if not title or any(ord(character) < 32 for character in title + credit):
            raise ValueError(f"Invalid music display text: {uuid}")
        tracks.append({"uuid": uuid, "guid": guid, "fileID": clip["fileID"], "tag": row["Tag"],
                       "title": title, "credit": credit, "locked": bool(row["IsManualUnlock"]),
                       "displayTitle": SIZE_TAG.sub("", title), "displayCredit": SIZE_TAG.sub("", credit),
                       "source": entry["source"], "sha256": entry["sha256"], "asset": f"music/{uuid}.ogg",
                       "frames": frames, "sampleRate": sample_rate})
    if not any(not row["locked"] for row in tracks):
        raise ValueError("The Windows music master has no available tracks")
    return {"schemaVersion": 1, "sourceSHA256": digest(master), "tracks": tracks}


def music_config(playlist, *, library=False):
    rows = []
    for row in playlist["tracks"]:
        if library or not row["locked"]:
            values = (row["uuid"], "assets:/" + row["asset"], row["displayTitle"], row["displayCredit"])
            values = ", ".join(json.dumps(value, ensure_ascii=False) for value in values)
            locked = (", true" if row["locked"] else ", false") if library else ""
            if library and row.get("unlockChapter"):
                locked += ", " + json.dumps(row["unlockChapter"])
            rows.append(f"    {{{values}, {row['frames']} / {row['sampleRate']}{locked}}},")
    prefix = "room_music_autoplay = true\nroom_music_catalog" if library else "local tracks"
    return prefix + " = {\n" + "\n".join(rows) + "\n}\n"


def stage_legacy_controls(project):
    example = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    descriptor_path = project / "project.azureproject"
    descriptor = json.loads(descriptor_path.read_bytes())
    assets = project / "assets"
    level_path, ui_path = assets / "room.azurelevel", assets / "timer.rml"
    level = json.loads(level_path.read_bytes())
    ui = ui_path.read_text(encoding="utf-8")
    activate_room_control(descriptor, level, "music", (*MUSIC_ACTIONS, *MUSIC_SELECTIONS))
    level["nodes"][-1]["components"]["azure.audio-source"] = {
        "type": "azure.audio-source", "version": 1, "data": {"volume": .5},
    }
    listing = "\n".join(
        f'<button id="music-{action}" data-action="music-{action}" style="display: none;"></button>'
        for action in MUSIC_SELECTIONS
    )
    controls = (example / "music.rml").read_text(encoding="utf-8").replace("{{tracks}}", listing)
    style, body = controls.split("</style>\n", 1)
    ui = replace_once(ui, "</style>", style + "</style>")
    ui = replace_once(ui, "</body>", body + "</body>")
    write(descriptor_path, descriptor)
    write(level_path, level)
    ui_path.write_text(ui, encoding="utf-8", newline="\n")


def music_source_name(track_id):
    return MUSIC_SOURCE_PREFIX + str(UUID(track_id))


def stage_music_sources(level, tracks):
    controller, = (node for node in level["nodes"] if node["id"] == "room-music")
    controller["components"].pop("azure.audio-source")
    existing = {node["id"] for node in level["nodes"]}
    bindings = []
    for track in tracks:
        identity = track["uuid"]
        node = music_source_name(identity)
        if node in existing:
            raise ValueError(f"Duplicate room music source: {node}")
        existing.add(node)
        level["nodes"].append({"id": node, "components": {"azure.audio-source": {
            "type": "azure.audio-source", "version": 1,
            "data": {"asset": "", "volume": 0, "gainFadeMs": GAIN_FADE_MS},
        }}})
        bindings.append(f"    [{json.dumps(identity)}] = {json.dumps(node)},")
    return "room_music_crossfade_sources = {\n" + "\n".join(bindings) + "\n}\n"


def playlist_with_story_unlocks(playlist):
    playlist = deepcopy(playlist)
    for row in playlist["tracks"]:
        original = STORY_UNLOCKS.get(row["uuid"])
        if original:
            if not row["locked"] or row.get("unlockChapter", original) != original:
                raise ValueError(f"Invalid original music unlock: {row['uuid']}")
            row["unlockChapter"] = original
        chapter = row.get("unlockChapter")
        if chapter is not None and (not row["locked"] or not isinstance(chapter, str) or not chapter):
            raise ValueError(f"Invalid story condition for music: {row['uuid']}")
    return playlist



def paged_music_markup(document):
    entries = re.compile(
        r'^[ \t]*<button id="music-select-(\d+)" data-action="music-select-\1"[^>]*>[^\n]*?</button>[ \t]*\n?',
        re.MULTILINE,
    )
    return entries.sub(lambda entry: entry[0] if int(entry[1]) <= len(MUSIC_SELECTIONS) else "", document)


def normalize_music_page(room):
    path = room / "assets/timer.rml"
    if not path.is_file():
        return
    current = path.read_text(encoding="utf-8")
    paged = paged_music_markup(current)
    if paged != current:
        if path.stat().st_nlink != 1:
            raise ValueError('Music menu requires an independently writable file')
        before = digest(path)
        path.write_text(paged, encoding="utf-8", newline="\n")
        update_ui_receipts(room, documentSHA256=(before, digest(path)))


def stage_playlist(room, output, playlist, register_media):
    playlist = playlist_with_story_unlocks(playlist)
    available = sum(not row["locked"] for row in playlist["tracks"])
    if not available:
        raise ValueError("The music library has no available tracks")
    with room_copy(room, output) as project:
        assets = project / "assets"
        register_media(assets)
        write(project / "music-receipt.json", playlist)
        catalog = assets / ROOM_MUSIC_CATALOG
        standard = catalog.is_file()
        if not standard:
            stage_legacy_controls(project)
        normalize_music_page(project)
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        config = music_config(playlist, library=True) + stage_music_sources(level, playlist["tracks"])
        write(level_path, level)
        if standard:
            catalog.write_text(config, encoding="utf-8", newline="\n")
        else:
            example = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/music.lua"
            (assets / "music.lua").write_text(config + example.read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    return {"tracks": len(playlist["tracks"]), "available": available,
            "sourceSHA256": playlist["sourceSHA256"]}


def stage_music(room, output, source, audio_catalog, audio_probe):
    playlist = music_catalog(source, audio_catalog, audio_probe)
    return stage_playlist(room, output, playlist,
                          lambda assets: stage_live_audio_media(source, playlist["tracks"], assets))


def mount_registered_music(room, registered, output):
    if not (room / "assets" / ROOM_MUSIC_CATALOG).is_file():
        raise ValueError("The room must declare the standard music catalog")
    playlist = json.loads((registered / "music-receipt.json").read_bytes())
    if playlist.get("schemaVersion") != 1:
        raise ValueError("Unsupported music receipt version")
    registered_assets = (registered / "assets").resolve(strict=True)
    entries = []
    seen = set()
    for row in playlist["tracks"]:
        identity = str(UUID(row["uuid"]))
        relative = Path(row["asset"])
        if (row["uuid"] != identity or identity in seen or relative.parent != Path("music")
                or relative.stem != identity or relative.suffix not in (".ogg", ".wav")
                or type(row["locked"]) is not bool):
            raise ValueError(f"Invalid registered track: {relative}")
        source = (registered_assets / relative).resolve(strict=True)
        if not source.is_relative_to(registered_assets) or not source.is_file():
            raise ValueError(f"Invalid registered music source: {relative}")
        if digest(source) != row["sha256"]:
            raise ValueError(f"Registered music source digest differs: {relative}")
        meta = source.with_suffix(source.suffix + ".azmeta")
        registration = json.loads(meta.read_bytes())
        if (registration["schemaVersion"] != 1 or registration["id"] != identity
                or registration["settings"]["retainSourceSnapshot"] is not False):
            raise ValueError(f"Invalid music registration: {relative}")
        seen.add(identity)
        entries.append((relative, source, meta))

    def register_media(assets):
        (assets / "music").mkdir(exist_ok=True)
        for relative, source, meta in entries:
            destination = assets / relative
            os.link(source, destination)
            shutil.copyfile(meta, destination.with_suffix(destination.suffix + ".azmeta"))

    return stage_playlist(room, output, playlist, register_media)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("room", "output"):
        parser.add_argument("--" + argument, type=Path, required=True)
    selection = parser.add_mutually_exclusive_group(required=True)
    selection.add_argument("--source", type=Path)
    selection.add_argument("--registered-room", type=Path)
    parser.add_argument("--audio-catalog", type=Path)
    parser.add_argument("--audio-probe", type=Path)
    args = parser.parse_args()
    if args.registered_room:
        if args.audio_catalog or args.audio_probe:
            parser.error("Use the registered room receipt without a source catalog or probe")
        result = mount_registered_music(args.room, args.registered_room, args.output)
    else:
        if not (args.audio_catalog and args.audio_probe):
            parser.error("--source requires --audio-catalog and --audio-probe")
        result = stage_music(args.room, args.output, args.source, args.audio_catalog, args.audio_probe)
    print(json.dumps(result))
