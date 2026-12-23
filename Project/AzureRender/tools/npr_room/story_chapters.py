"""Compile the original tutorial and a sequence of main chapters into room story data."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
from uuid import UUID

from tools.npr_room.build_ambient_room import AMBIENT_ENUM, ambient_names
from tools.npr_room.build_voice_room import LANGUAGES, lua_string, voice_source_index, voiced_audio
from tools.npr_room.reference_inventory import digest
from tools.npr_room.skinned_mesh_export import UnityScene
from tools.npr_room.story_routes import COMMAND_ENUM, SCENARIO_READER, command_names


OPENING_CHAPTERS = ("tutorial_01", "main_01")
DIRECTION_MUSIC_MASTER = "Assets/App/BulbulAssets/MasterData/ScriptableObjects/DirectionMusicMaster.asset"
BRANCHES = {"Jump", "Selection", "TutorialSelection"}
COMMANDS = BRANCHES | {"AddTextLoop", "StartTextLoop", "Text", "WaitForSeconds", "PlayBGM", "ChangeWindowView", "EndScenario", "StartSelectOnce",
                      "TutorialFocusPomodoro", "TutorialFocusTodo", "TutorialFocusNote", "ChangeMotion",
                      "TalkLogOnlyPlayBGM", "ChangeLayout", "ReadNextForScript", "DeactivateNormalText", "PlayAmbientBGM",
                      "SetDirectionDelaySeconds", "DirectionGlitch1", "DirectionScreenMove", "DirectionBlackOut",
                      "DirectionMonochromeNoise", "DirectionChromaticAberration", "VoiceDefectRatio",
                      "DirectionGameStartCamera", "BlackFadeOut", "StartEndCredits", "FinishEndCredits", "ChangeVolumeBGM",
                      "CameraStop_1", "ScreenSharing_1_Play", "ScreenSharing_1_End", "PlaySE", "DirectionAdjustAllUnstable"}


def translations(row):
    return {language: row[language] for language in LANGUAGES}


def timing(value, row):
    number = float(value or 0)
    if not math.isfinite(number) or number < 0:
        raise ValueError(f"Invalid non-negative story timing at row {row}")
    return number


def motion_commands(row, position):
    before, after = (timing(row[field], position) for field in ("Arg1", "Arg2"))
    steps = []
    if before:
        steps.append(dict(command="WaitForSeconds", row=position, seconds=before))
    steps.append(dict(command="ChangeMotion", row=position, id=row["ID"],
                      bodyMotion=int(row["BodyMotion"]), faceMotion=int(row["FacialMotion"])))
    if after:
        steps.append(dict(command="WaitForSeconds", row=position, seconds=after))
    return steps


def scene_sound(arguments, position, sources, native):
    name, loop_value, delay, stop = arguments
    loop = float(loop_value or 0)
    matches = sources.get(name, [])
    if len(matches) != 1 or loop not in (0, 1):
        raise ValueError(f"Invalid story sound at row {position}: {name}")
    guid, clip = matches[0]
    sample = native.get(clip["sha256"] + ".ogg", {})
    frames, rate = sample.get("frames", 0), sample.get("sampleRate", 0)
    if frames <= 0 or rate <= 0:
        raise ValueError(f"Missing original audio duration for story sound at row {position}: {name}")
    return {"sceneSoundGuid": guid, "soundAsset": f"story-se/{UUID(guid)}.ogg",
            "frames": frames, "sampleRate": rate, "loop": loop == 1, "delaySeconds": timing(delay, position),
            "stopSeconds": -1 if float(stop or 0) == -1 else timing(stop, position)}


def compile_chapters(story, names, audio_catalog, native_audio, selected):
    return _compile_chapters(story, names, audio_catalog, native_audio, selected, {1, 18})


def compile_extra_chapters(story, names, audio_catalog, native_audio, selected):
    """Compile environment episodes separately from level-based progression."""
    return _compile_chapters(story, names, audio_catalog, native_audio, selected, {24})


def compile_smalltalk_chapters(story, names, audio_catalog, native_audio, selected):
    """The short conversations have no title or archive entry."""
    return _compile_chapters(story, names, audio_catalog, native_audio, selected, {23})


def compile_side_chapter(story, names, audio_catalog, native_audio, identity, category):
    """Compile a separately gated side story without changing the main progression."""
    if type(category) is not int or not 50 <= category <= 56 or not isinstance(identity, str) or not identity:
        raise ValueError("Expected a named special scenario")
    chapters, media = _compile_chapters(story, names, audio_catalog, native_audio, [identity], {category})
    return chapters[0], media


def _compile_chapters(story, names, audio_catalog, native_audio, selected, categories):
    groups = {row["ID"]: row for row in story["groups"]}
    localization = {row["ID"]: row for row in story["localization"]}
    voice_index = voice_source_index(audio_catalog)
    chapters, media = [], {}
    if not selected or len(set(selected)) != len(selected):
        raise ValueError("Select a unique set of story chapters")
    for identity in selected:
        group = groups[identity]
        positions = story["commandsByGroup"][identity]
        source = story["commands"]
        offsets, commands = {}, []
        if not positions or len(set(positions)) != len(positions):
            raise ValueError(f"Expected original ordered story rows for {identity}")
        for index, position in enumerate(positions, 1):
            if source[position]["ScenarioGroupID"] != identity:
                raise ValueError(f"Story row {position} belongs to a different chapter")
            offsets.setdefault(source[position]["ID"], index)
        for position in positions:
            row = source[position]
            command = names.get(int(row["Command"]))
            if command not in COMMANDS:
                raise ValueError(f"Unsupported opening story command at row {position}: {row['Command']}")
            arguments = [row[f"Arg{index}"] for index in range(1, 5)]
            compiled = {"row": position, "id": row["ID"], "command": command, "arguments": arguments}
            if command in BRANCHES:
                if arguments[0] not in offsets:
                    raise ValueError(f"Unknown local story target at row {position}: {arguments[0]}")
                compiled["target"] = offsets[arguments[0]]
            if command == "StartTextLoop":
                option = offsets.get(arguments[2])
                if not option or names[int(source[positions[option - 1]]["Command"])] != "Selection":
                    raise ValueError(f"Expected a group-local Selection at row {position}")
                low, high = (timing(value, position) for value in arguments[:2])
                if high < low or not any(c["command"] == "AddTextLoop" for c in commands):
                    raise ValueError(f"Invalid text loop at row {position}")
                compiled.update(optionStart=option, minDelay=low, maxDelay=high,
                                choiceDelay=timing(arguments[3], position))
            if command in {"Selection", "TutorialSelection", "Text", "AddTextLoop"}:
                localized = localization[row["LocalizationID"]]
                compiled.update(localization=localized["ID"], translations=translations(localized))
            if command == "TutorialSelection":
                compiled["usedKey"] = int(arguments[1])
            if command in {"Text", "ChangeMotion", "AddTextLoop"}:
                compiled.update(bodyMotion=int(row["BodyMotion"]), faceMotion=int(row["FacialMotion"]),
                                look={"scale": float(row["LookScale"]), "seconds": timing(row["LookSpeedSeconds"], position),
                                      "ease": int(row["LookEaseType"])})
            if command in {"Text", "AddTextLoop"}:
                compiled.update(talker=int(row["Talker"]), delay=timing(arguments[0], position),
                                hold=timing(arguments[1], position), moveMouth=command == "AddTextLoop" or arguments[2] == "0")
                if localized["Voice"]:
                    voice, audio = voiced_audio(localized, voice_index, native_audio, f"story row {position}")
                    compiled.update(voice)
                    media[audio["guid"]] = audio
            if command == "WaitForSeconds":
                compiled["seconds"] = timing(arguments[0], position)
            elif command == "BlackFadeOut":
                compiled["seconds"] = timing(arguments[0], position)
            elif command == "CameraStop_1":
                compiled["holdSeconds"] = -1 if float(arguments[1]) == -1 else timing(arguments[1], position)
            elif command == "PlaySE":
                compiled.update(scene_sound(arguments, position, voice_index, native_audio))
            elif command == "DirectionAdjustAllUnstable":
                ratio = timing(arguments[0], position)
                timing(arguments[1], position)
                if not all(arguments[:2]) or ratio > 1 or arguments[2].lower() not in ("", "linear", "issine", "0"):
                    raise ValueError(f"Invalid group instability at row {position}")
            elif command == "ChangeVolumeBGM":
                target = float(arguments[1])
                if not arguments[0] or not math.isfinite(target):
                    raise ValueError(f"Invalid story music gain at row {position}")
                compiled.update(track=arguments[0], gain=max(0.0, min(1.0, target)),
                                seconds=timing(arguments[2], position))
            elif command in {"PlayBGM", "TalkLogOnlyPlayBGM"}:
                if not arguments[0] or not math.isfinite(float(arguments[1])):
                    raise ValueError(f"Invalid story music at row {position}")
                timing(arguments[2], position)
                timing(arguments[3], position)
            commands.append(compiled)
        category, episode, level = (int(group[key]) for key in ("Scenario", "EpisodeNumber", "UnlockLevel"))
        if category not in categories or episode < 1 or level < 0:
            raise ValueError(f"Unexpected opening story progression: {identity}")
        header = dict(group=identity, category=category, episode=episode, unlockLevel=level, musicLoop=identity != "main_32")
        if category == 23:
            if group["TitleLocalizationID"] != "0" or group["SubtitleLocalizationID"] != "0":
                raise ValueError(f"Unexpected title for short conversation: {identity}")
        else:
            header["title"] = translations(localization[group["TitleLocalizationID"]])
            header["subtitle"] = translations(localization[group["SubtitleLocalizationID"]])
        chapters.append(dict(header, commands=commands))
    return chapters, list(media.values())


def main_chapters(groups, last_episode):
    ordered = sorted((int(g["EpisodeNumber"]), g["ID"]) for g in groups
                     if int(g["Scenario"]) == 1 and int(g["EpisodeNumber"]) <= last_episode)
    if last_episode < 1 or [episode for episode, _ in ordered] != list(range(1, last_episode + 1)):
        raise ValueError("Expected one main chapter for each episode through the selected episode")
    return [OPENING_CHAPTERS[0], *(identity for _, identity in ordered)]


def direction_music_catalog(master, chapters, audio, playback):
    titles = {row["arguments"][0] for chapter in chapters for row in chapter["commands"]
              if row["command"] in {"PlayBGM", "TalkLogOnlyPlayBGM"}}
    catalog = {}
    for row in UnityScene(master).read(11400000)["AudioCollection"]:
        name = row["Title"]
        if name not in titles:
            continue
        reference = row["AudioClip"]
        guid = UUID(reference["guid"])
        clip = audio[guid.hex]
        duration = playback[clip["sha256"] + ".ogg"]
        frames, rate = duration["frames"], duration["sampleRate"]
        if (reference["fileID"] != 8300000 or reference["type"] != 3 or name in catalog
                or frames <= 0 or rate <= 0 or Path(clip["source"]).suffix.lower() != ".ogg"):
            raise ValueError(f"Invalid original direction music: {name}")
        catalog[name] = dict(guid=guid.hex, asset=f"story-music/{guid}.ogg", source=clip["source"],
                             sha256=clip["sha256"], frames=frames, sampleRate=rate)
    for chapter in chapters:
        for row in chapter["commands"]:
            if row["command"] in {"PlayBGM", "TalkLogOnlyPlayBGM"}:
                name = row["arguments"][0]
                clip = catalog.get(name)
                if clip and float(row["arguments"][2]) * clip["sampleRate"] >= clip["frames"]:
                    raise ValueError(f"Story music offset outside the original recording at row {row['row']}")
    return catalog


def extract(source, inventory, audio_catalog, audio_probe, last_episode=1):
    command_enum, reader = source / COMMAND_ENUM, source / SCENARIO_READER
    story = json.loads(inventory.read_bytes())
    audio = json.loads(audio_catalog.read_bytes())["slots"]
    playback = json.loads(audio_probe.read_bytes())["files"]
    chapters, media = compile_chapters(story,
        command_names(command_enum.read_text(encoding="utf-8-sig")), audio,
        playback, main_chapters(story["groups"], last_episode))
    commands = Counter(row["command"] for chapter in chapters for row in chapter["commands"])
    ambient = {}
    if "PlayAmbientBGM" in commands:
        source_names = {name: code for code, name in ambient_names(source / AMBIENT_ENUM).items()}
        ambient = {row["arguments"][0]: source_names[row["arguments"][0]] for chapter in chapters
                   for row in chapter["commands"] if row["command"] == "PlayAmbientBGM"}
    result = {"schemaVersion": 1, "sourceSHA256": {
        "inventory": digest(inventory), "commandEnum": digest(command_enum), "reader": digest(reader),
        "audioCatalog": digest(audio_catalog), "audioProbe": digest(audio_probe)},
        "chapters": chapters, "media": media, "commandCounts": dict(commands)}
    if ambient:
        result.update(ambientIDs=ambient, ambientEnumSHA256=digest(source / AMBIENT_ENUM))
    sounds = {row["sceneSoundGuid"]: row["soundAsset"] for chapter in chapters for row in chapter["commands"]
              if row["command"] == "PlaySE"}
    if sounds:
        result["sceneSounds"] = [{"guid": guid, "asset": asset, "source": audio[guid]["source"],
                                  "sha256": audio[guid]["sha256"]} for guid, asset in sounds.items()]
    master = source / DIRECTION_MUSIC_MASTER
    if master.is_file():
        tracks = direction_music_catalog(master, chapters, audio, playback)
        if tracks:
            result["directionMusic"] = tracks
            result["sourceSHA256"]["directionMusicMaster"] = digest(master)
    return result


def lua_value(value):
    if isinstance(value, str):
        return lua_string(value)
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)) and math.isfinite(value):
        return str(value)
    if isinstance(value, list):
        return "{" + ",".join(lua_value(item) for item in value) + "}"
    if isinstance(value, dict):
        return "{" + ",".join(f"[{lua_string(key)}]={lua_value(item)}" for key, item in value.items()) + "}"
    raise ValueError(f"Unsupported story program value: {value!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("source", "inventory", "audio-catalog", "audio-probe", "output"):
        parser.add_argument("--" + argument, type=Path, required=True)
    parser.add_argument("--lua-output", type=Path)
    parser.add_argument("--through-main-episode", type=int, default=1)
    args = parser.parse_args()
    data = extract(args.source, args.inventory, args.audio_catalog, args.audio_probe, args.through_main_episode)
    with args.output.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(data, stream, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
        stream.write("\n")
    if args.lua_output:
        with args.lua_output.open("x", encoding="utf-8", newline="\n") as stream:
            stream.write("local room_story_chapters = " + lua_value(data["chapters"]) + "\n")
    print(json.dumps({"chapters": len(data["chapters"]), "media": len(data["media"]), "commands": data["commandCounts"]}))
