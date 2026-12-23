"""Attach source episodes to a local Room preview. Never edit the original installation."""

from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re

from .room_desk_book import local_input, replace_once
from .room_parity_audit import checked, load, require
from .room_picture_pack import TIMER, VOICE, WEATHER, check_manifest, source_inputs
from .room_picture_progress import compact_chapter
from .room_story_windows import AMBIENT, mount_windows
from .story_chapters import compile_chapters, lua_value, main_chapters


# This is the exported MainScenario order, independent of voice names and source row numbers.
SEQUENCE = (("main_33", 33, 34, 1136, 12), ("later_02", 35, 36, 1046, 17), ("later_03", 36, 37, 1063, 14))
LANGUAGES = {"ZhHans", "ZhHant", "Ja", "En", "Pt", "Ko", "Ru"}
REPLAY = "opening-story-replay-"
BUTTON = '<button id="{0}" class="opening-story-button" data-action="{0}"></button>'
VOICE_LOCK = "c0b355557080ea1c46ed37cd106c9193d1cb1509d708829be23ed9c59378793c"


def check_voices(names, files):
    require(type(names) is list and len(names) == 38
            and all(type(name) is str and name.startswith("assets/voice/") and VOICE.fullmatch(name) for name in names)
            and sorted(set(names)) == names, "Unexpected sequence of chapter voices")
    require(all(k in files and type(files[k]) is str and re.fullmatch("[a-f0-9]{64}", files[k]) for k in names),
            "Missing chapter voice")
    manifest = "\n".join(k + " " + files[k] for k in names)
    require(hashlib.sha256(manifest.encode("ascii")).hexdigest() == VOICE_LOCK, "Unverified chapter recording")
    return set(names) | {name + ".azmeta" for name in names}


def voice_metadata(name):
    return dict(schemaVersion=1, id=Path(name).stem, settings=dict(retainSourceSnapshot=False))


def check_content(base, inventory, files, picture, progression):
    """Check optional voice packs independently. The player needs no access to the source export."""
    if "smallTalkVoices" in inventory:
        from .room_smalltalk import verify as verify_small_talk
        inventory, files = verify_small_talk(inventory, files)
    if "extraVoices" in inventory:
        from .room_extra_story import verify as verify_extra
        inventory, files = verify_extra(inventory, files)
    if "environmentShop" in inventory:
        from .room_environment_shop import verify as verify_shop
        inventory = verify_shop(inventory, files)
    if "storyWindowControl" in inventory:
        require("environmentShop" not in inventory and inventory.get("storyWindows") is True
                and inventory["overrides"].count(AMBIENT) == 1 and AMBIENT in files
                and files[AMBIENT] == inventory["storyWindowControl"], "Missing story window controller")
        inventory = dict(inventory, overrides=[name for name in inventory["overrides"] if name != AMBIENT])
    if "restVoices" in inventory:
        from .room_rest_voice import verify as verify_rest
        inventory, files = verify_rest(inventory, files)
    if "phaseVoices" in inventory:
        from .room_phase_voice import verify as verify_dialogue
        inventory, files = verify_dialogue(inventory, files)
    if "scriptTables" in inventory:
        from .room_script_data import verify
        inventory, files = verify(inventory, files)
    overrides = inventory["overrides"]
    require(len(overrides) == len(set(overrides)) and set(overrides) <= set(files), "Invalid override inventory")
    if "storyWindows" in inventory:
        require(inventory["storyWindows"] is True and "mainVoices" in inventory and WEATHER in overrides,
                "Incomplete story window bindings")
    if "mainVoices" in inventory:
        voices = check_voices(inventory["mainVoices"], files)
        require(voices | {TIMER} <= set(overrides), "Missing chapter media metadata")
        for name in inventory["mainVoices"]:
            blob = json.dumps(voice_metadata(name), separators=(",", ":")).encode("ascii")
            require(hashlib.sha256(blob).hexdigest() == files[name + ".azmeta"], "Unexpected voice identifier")
        files = files.keys() - voices
        overrides = set(overrides) - voices
        if not picture:
            overrides.remove(TIMER)
            if inventory.get("storyWindows"):
                overrides.remove(WEATHER)
            require(len(files) == 3412, "Invalid base edition")
    check_manifest(base, overrides, files, picture, progression=progression)


def validate_chapters(chapters):
    require(len(chapters) == len(SEQUENCE), "Expected the three missing main episodes")
    for chapter, (name, episode, level, first, count) in zip(chapters, SEQUENCE, strict=True):
        require((chapter["group"], chapter["category"], chapter["episode"], chapter["unlockLevel"])
                == (name, 1, episode, level), "Wrong story group or unlock level")
        commands = chapter["commands"]
        require([row["row"] for row in commands] == list(range(first, first + count)), "Source row mismatch")
        expected = ["PlayBGM"] + (["ChangeWindowView"] if episode > 33 else [])
        expected.extend(["Text"] * (count - len(expected)))
        require([row["command"] for row in commands] == expected
                and commands[0]["arguments"][0] == ("Nostalgia" if episode == 36 else "Spoon")
                and (episode == 33 or commands[1]["arguments"][0] == "Night"), "Unexpected direction cues")
        labels = [chapter["title"], chapter["subtitle"]]
        for row in commands:
            if row["command"] == "Text":
                labels.append(row["translations"])
                require(row["sampleRate"] == 48000 and row["frames"] > 0 and row["voice"],
                        "Missing source dialogue")
        require(all(type(v) is dict and v.keys() == LANGUAGES and all(type(text) is str and text.strip() for text in v.values())
                    for v in labels), "Incomplete translations")


def strip_indentation(text):
    """Preserve every literal and line number. Reject all ways strings can span lines."""
    require(not re.search(r"\[=*\[|\\(?:z|[\r\n])", text), "Multiline Lua source requires explicit handling")
    packed = re.sub(r"(?m)^ +", "", text)
    require(len(packed.encode("utf-8")) <= 1024**2, "Room controller exceeds the Lua source limit")
    return packed


def extend(project, document, timer, chapters, main_groups):
    validate_chapters(chapters)
    require(main_groups == [f"main_{n:02d}" for n in range(1, 34)] + ["later_01", "later_02", "later_03"],
            "Incomplete main route")
    project = deepcopy(project)
    inputs = project["runtime"]["input"]
    expected = {REPLAY + str(i) for i in range(1, 35)}
    require({k for k in inputs if k.startswith(REPLAY)} == expected and
            all(inputs[k] == [] and document.count(BUTTON.format(k)) == 1 for k in expected),
            "Expected the original 34 replay actions")
    for i in range(35, 38):
        key = REPLAY + str(i)
        require(key not in document, "Duplicate replay button")
        inputs[key] = []
    # The old action 34 belongs to later_01 and keeps its meaning in existing input recordings.
    document = replace_once(document, BUTTON.format(REPLAY + "34"),
                            "\n".join(BUTTON.format(REPLAY + str(i)) for i in (35, 34, 36, 37)))
    first, second, third = map(compact_chapter, chapters)
    attach = "\n".join(("assert(#room_story_chapters==34 and room_story_chapters[34].group=='later_01')",
                        "table.insert(room_story_chapters,34," + first + ")",
                        "room_story_chapters[36]=" + second,
                        "room_story_chapters[37]=" + third))
    timer = replace_once(timer, "local opening_tracks = ", attach + "\nlocal opening_tracks = ")
    timer = replace_once(timer, "room_main_groups = " + lua_value(main_groups[:32]),
                         "room_main_groups = " + lua_value(main_groups))
    timer = replace_once(timer, """        if type(saved) ~= "table" then saved = {1, {}, {}, {}} end
        if saved[1] ~= 1 then return nil end
        local played = {}
        if type(saved[2]) == "table" then
            for _, identity in ipairs(saved[2]) do
                if type(identity) == "string" then played[identity] = true end
            end
        end""", """        if saved == nil then saved = {1, {}, {}, {}} end
        if type(saved) ~= "table" or saved[1] ~= 1 or #saved ~= 4 then return nil end
        for i=2,4 do if type(saved[i]) ~= "table" then return nil end end
        local played = {}
        for _, identity in ipairs(saved[2]) do
            if type(identity) ~= "string" or identity == "" or played[identity] then return nil end
            played[identity] = true
        end""")
    # Previously completed later_01 may precede main_33 in a play history. A missing episode
    # still stops the contiguous prefix. Never mutate the saved roster merely by reading it.
    previous = """    for _, group in ipairs(saved[2]) do
        if group == groups[episode + 1] then episode = episode + 1 end
    end"""
    timer = replace_once(timer, previous, """    local seen = {}
    for _, group in ipairs(saved[2]) do
        if type(group) ~= "string" or group == "" or seen[group] then return 0 end
        seen[group] = true
    end
    while groups[episode + 1] and seen[groups[episode + 1]] do episode = episode + 1 end""")
    timer = replace_once(timer, "    local function showPage()", """    local function replayName(index)
        if chapters == room_story_chapters then
            if index == 34 then return "replay-35" end
            if index == 35 then return "replay-34" end
        end
        return "replay-" .. tostring(index)
    end

    local function showPage()""")
    require(timer.count('"replay-" .. index') == 3, "Unexpected replay actions")
    timer = timer.replace('"replay-" .. index', 'replayName(index)')
    timer = replace_once(timer, '"replay-" .. replayEntries[row]', 'replayName(replayEntries[row])')
    return project, document, strip_indentation(timer)


def assemble(original, dev, sources, edits, existing):
    from .room_graphics_live import ENTRY, LEVEL, UI
    story, _, commands = source_inputs(original, dev)
    source = Path("Assets/Scripts/Assembly-CSharp/Bulbul")
    for name, digest in (
            ("WindowViewService.cs", "0da44040fc58f591e447406d49c349ed4866e6034142138440ab858122ff7d72"),
            ("ScenarioReader.cs", "a7a028293b9262d6e0400e40482a5beae54706e8943b77c31cac4ef7160addb2"),
            ("MasterData/ScenarioType.cs", "ea40d39676bcd0e340bf49a1452fc6d9c4db6ce0ffa14682699ab4722b973904"),
            ("MasterDataLoader.cs", "2a57b7b4b6979ff56edf32efc82718688605a299cfc62b76594e4dc16781f3c3"),
            ("ScenarioGroupMasterWrapper.cs", "d3a8b63f67f338d4e056b9a72f1334f323d2a587eeacfa76a0c8ac72dc5e4a76"),
            ("FacilityStory.cs", "1f1187694c8c0c32cd4b26a68d229badb58176c552fc8d2aef4829c3961f0af1")):
        checked(local_input(original, source / name), digest)
    groups = [row for row in story["groups"] if int(row["Scenario"]) == 1]
    require(len(groups) == 36, "Unexpected main episode count")
    route = main_chapters(groups, len(groups))[1:]
    tracks = load(dev / "audio-catalog/audio-catalog.json")["slots"]
    native = load(dev / "audio-playback/native-audio-report.json")["files"]
    chapters, clips = compile_chapters(story, commands, tracks, native, [row[0] for row in SEQUENCE])
    timer = edits[TIMER] if TIMER in edits else sources[TIMER].read_text(encoding="utf-8")
    entry, document, timer = extend(edits[ENTRY], edits[UI], timer, chapters, route)
    weather = edits[WEATHER] if WEATHER in edits else sources[WEATHER].read_text(encoding="utf-8")
    level, timer, weather = mount_windows(edits[LEVEL], timer, weather, sources[AMBIENT].read_text(encoding="utf-8"))
    merged = {**edits, ENTRY: entry, UI: document, LEVEL: level, TIMER: timer, WEATHER: weather}
    files = {"assets/" + clip["asset"]: clip["sha256"] for clip in clips}
    require(len(clips) == len(files) and
            {f"assets/{row['asset']}" for c in chapters for row in c["commands"] if row["command"] == "Text"}
            == files.keys(), "Missing audio reference")
    names = sorted(files)
    keys = check_voices(names, files)
    require(not keys.intersection(sources) and not keys.intersection(merged)
            and not keys.intersection(existing), "Chapter asset collision")
    ids = {load(path)["id"] for key, path in sources.items() if key.endswith(".azmeta")}
    ids.update(data["id"] for key, data in merged.items() if key.endswith(".azmeta"))
    audio = {}
    for label, digest in files.items():
        identity = Path(label).stem
        require(identity not in ids, "Duplicate voice identifier")
        ids.add(identity)
        path = local_input(dev, "audio-catalog/media/" + digest + ".ogg")
        checked(path, digest)
        audio[label] = path, digest
        merged[label + ".azmeta"] = voice_metadata(label)
    require(sum(path.stat().st_size for path, _ in audio.values()) <= 4 * 1024**2, "Voice bundle over budget")
    return merged, audio, names
