"""Stage original click responses with localized text and exact voice clips."""

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path
import re
import shutil
import tempfile
from uuid import UUID

from tools.npr_room.build_work_calendar import calendar_script, work_rewards
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media


LANGUAGES = ("ZhHans", "ZhHant", "Ja", "En", "Ko", "Pt", "Ru")


def voice_source_index(catalog):
    sources = defaultdict(list)
    for guid, row in catalog.items():
        path = Path(row["source"])
        if path.suffix.lower() == ".ogg":
            sources[path.stem].append((guid, row))
    return sources


def voiced_audio(localized, sources, native, context):
    voice = localized["Voice"]
    matches = sources[voice]
    if len(matches) != 1:
        raise ValueError(f"Expected one original voice source for {context}: {voice}")
    guid, clip = matches[0]
    uuid = str(UUID(guid))
    asset = f"voice/{uuid}.ogg"
    media = {"source": clip["source"], "sha256": clip["sha256"], "guid": guid, "uuid": uuid, "asset": asset}
    sample = native[clip["sha256"] + ".ogg"]
    frames, rate = sample["frames"], sample["sampleRate"]
    if frames <= 0 or rate <= 0:
        raise ValueError(f"Invalid decoded line duration in {context}")
    return {"localization": localized["ID"], "voice": voice, "audioGuid": guid, "asset": asset,
            "frames": frames, "sampleRate": rate,
            "translations": {language: localized[language] for language in LANGUAGES}}, media


def spoken_line(row, localized, sources, native, context):
    line, media = voiced_audio(localized, sources, native, context)
    delay, hold = float(row["Arg1"]), float(row["Arg2"])
    if not all(math.isfinite(value) and value >= 0 for value in (delay, hold)):
        raise ValueError(f"Invalid spoken line timing in {context}")
    return {**line, "delay": delay, "hold": hold, "bodyMotion": int(row["BodyMotion"]),
            "faceMotion": int(row["FacialMotion"]), "moveMouth": row["Arg3"] == "0"}, media


def timed_spoken_line(row, localized, sources, native, identity):
    cue = int(row["Arg1"])
    mode = float(row["Arg2"])
    mouth = int(row["Arg3"])
    look = {"scale": float(row["LookScale"]), "seconds": float(row["LookSpeedSeconds"]),
            "ease": int(row["LookEaseType"])}
    if (cue not in (0, 1, 2) or not math.isfinite(mode) or mode < -1 or mouth not in (-1, 0)
            or not all(math.isfinite(value) and value >= 0 for value in look.values())):
        raise ValueError(f"Invalid source timer voice animation instructions: {identity}")
    line, asset = voiced_audio(localized, sources, native, identity)
    return {**line, "animationCue": cue, "sourceArg2": mode, "speakBeforeMotion": mode == -1,
            "moveMouth": mouth != -1, "look": look, "bodyMotion": int(row["BodyMotion"]),
            "faceMotion": int(row["FacialMotion"])}, asset


REST_CUE_TYPES = {"morning": "550", "evening": "552"}
REST_TYPES = {"common": "10", "noon": "551", "night": "553"}
WORK_TYPES = {"common": "9", "morning": "500", "noon": "501", "evening": "502", "night": "503"}


def click_responses(story, catalog, native, category, *, timed=False):
    sources = voice_source_index(catalog)
    translations = {row["ID"]: row for row in story["localization"]}
    groups = sorted((row for row in story["groups"] if row["Scenario"] == category),
                    key=lambda row: int(row["EpisodeNumber"]))
    responses, media = [], {}
    if [int(row["EpisodeNumber"]) for row in groups] != list(range(1, len(groups) + 1)) or not groups:
        raise ValueError(f"Invalid click response sequence in scenario {category}")
    allowed = ("0", "22") if timed or category in REST_CUE_TYPES.values() else ("0",)
    for group in groups:
        group_id = group["ID"]
        rows = story["commandsByGroup"][group_id]
        if len(rows) != 1 or story["commands"][rows[0]]["Command"] not in allowed:
            raise ValueError(f"Expected one idle response command in {group_id}" if category == "8" else
                             f"Unexpected response command in {group_id} (scenario {category})")
        row = story["commands"][rows[0]]
        localized = translations[row["LocalizationID"]]
        decode = timed_spoken_line if row["Command"] == "22" else spoken_line
        line, original = decode(row, localized, sources, native, group_id)
        responses.append({"group": group_id, "sourceRow": rows[0], "episode": int(group["EpisodeNumber"]), **line})
        media[original["guid"]] = original
    return responses, list(media.values())


def idle_responses(story, catalog, native):
    return click_responses(story, catalog, native, "8")


def phase_responses(story, catalog, native, categories):
    pools, clips = {}, {}
    for band, category in categories.items():
        pools[band], media = click_responses(story, catalog, native, category)
        clips.update((clip["guid"], clip) for clip in media)
    return pools, list(clips.values())


def lua_string(value):
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return '"' + re.sub(r"[\x00-\x1f]", lambda match: f"\\{ord(match[0]):03d}", escaped) + '"'

def localized_text_config(translations, language):
    if isinstance(language, str):
        return lua_string(translations[language])
    return "{" + ", ".join(lua_string(translations[field]) for field in language) + "}"


def voice_line_config(row, language):
    asset = json.dumps("assets:/" + row["asset"])
    text = localized_text_config(row["translations"], language)
    seconds = f"{row['frames']} / {row['sampleRate']}"
    if "animationCue" in row:
        before = str(row["speakBeforeMotion"]).lower()
        return (f"{{{asset}, {text}, {seconds}, bodyMotion = {row['bodyMotion']}, "
                f"animationCue = {row['animationCue']}, speakBeforeMotion = {before}}}")
    return f"{{{asset}, {text}, {seconds}, {row['delay']}, {row['hold']}}}"


def phase_config(name, pools, language):
    arrays = []
    for band, rows in pools.items():
        lines = ",\n".join(voice_line_config(row, language) for row in rows)
        arrays.append(f"    {band} = {{\n{lines}\n    }}")
    return f"local {name} = {{\n" + ",\n".join(arrays) + "\n}\n"


def voice_config(responses, language, work=None, rest=None):
    lines = [f"    {voice_line_config(row, language)}," for row in responses]
    result = "local responses = {\n" + "\n".join(lines) + "\n}\n"
    for name, pools in (("work_responses", work), ("rest_responses", rest)):
        if pools:
            result += phase_config(name, pools, language)
    return result


def stage_voice(room, output, source, inventory, audio_catalog, audio_probe, language):
    example = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    story = json.loads(inventory.read_bytes())
    audio = json.loads(audio_catalog.read_bytes())["slots"]
    native = json.loads(audio_probe.read_bytes())["files"]
    responses, idle_media = idle_responses(story, audio, native)
    available = {group["Scenario"] for group in story["groups"]}
    work, work_media = {}, []
    rest, rest_media = {}, []
    if available.intersection(WORK_TYPES.values()):
        work, work_media = phase_responses(story, audio, native, WORK_TYPES)
    if available.intersection(REST_TYPES.values()):
        rest, rest_media = phase_responses(story, audio, native, REST_TYPES)
    media = list({row["guid"]: row for row in [*idle_media, *work_media, *rest_media]}.values())
    descriptor = json.loads((room / "project.azureproject").read_bytes())
    descriptor["runtime"]["input"]["room-voice-talk"] = []
    rewards = work_rewards(source)
    with tempfile.TemporaryDirectory(prefix="room-voice-", dir=output.parent) as parent:
        project = Path(parent) / "project"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        level_path, ui_path, timer = assets / "room.azurelevel", assets / "timer.rml", assets / "pomodoro.lua"
        level = json.loads(level_path.read_bytes())
        if any(node["id"] == "room-voice" for node in level["nodes"]):
            raise ValueError("Room already has a voice source")
        level["nodes"].append({"id": "room-voice", "components": {
            "azure.audio-source": {"type": "azure.audio-source", "version": 1, "data": {"volume": .5}},
        }})
        ui = ui_path.read_text(encoding="utf-8")
        style, body = (example / "room-voice.rml").read_text(encoding="utf-8").split("</style>\n", 1)
        ui = ui.replace("</style>", style + "</style>", 1).replace("</body>", body + "</body>", 1)
        timer_sources = [voice_config(responses, language, work, rest).encode("utf-8"),
                         (example / "room-voice.lua").read_bytes(), calendar_script(example, rewards)]
        stage_live_audio_media(source, media, assets)
        write(project / "project.azureproject", descriptor)
        write(project / "voice-receipt.json", {"schemaVersion": 1, "storySHA256": digest(inventory), "language": language,
                                               "responses": responses, "workResponses": work, "restResponses": rest, "media": media})
        write(project / "work-progression-receipt.json", rewards)
        for receipt in ("music-receipt.json", "ambient-receipt.json"):
            shutil.copyfile(room / receipt, project / receipt)
        write(level_path, level)
        ui_path.write_text(ui, encoding="utf-8", newline="\n")
        timer.write_bytes(b"\n".join(timer_sources))
        publish_directory(project, output)
    return {"responses": len(responses), "voiceSources": len(media), "languages": list(LANGUAGES)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("room", "source", "output", "inventory", "audio-catalog", "audio-probe"):
        parser.add_argument("--" + argument, type=Path, required=True)
    parser.add_argument("--language", choices=LANGUAGES, default="ZhHans")
    args = parser.parse_args()
    print(json.dumps(stage_voice(args.room, args.output, args.source, args.inventory, args.audio_catalog,
                                 args.audio_probe, args.language)))
