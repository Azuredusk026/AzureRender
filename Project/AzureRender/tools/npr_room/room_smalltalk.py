"""Use the original short conversations in the regular room story player."""

from copy import deepcopy
from pathlib import Path

from .room_desk_book import local_input
from .room_extra_story import SOURCES as EXTRA_SOURCES
from .room_main_story import LANGUAGES
from .room_parity_audit import checked, load, require
from .room_phase_voice import attach_pack, single, verify_pack
from .room_picture_pack import HERO, TIMER, source_inputs
from .room_rest_voice import EXAMPLES
from .room_script_data import table_file
from .smalltalk_room import content
from .story_chapters import compile_smalltalk_chapters

VOICE_PIN = "e59fba01ec91227d6725c0d32bfba9469248f3223637df9b7ee453f3c1226098"
SOURCES = {
    "SmallTalkSelector.cs": "9a721ab54b758bdd543d81e2003cf8e4d6a7552648f511ee9d7d93db867e99b2",
    "HeroineLookDirectionService.cs": "26aab2a9994b508928eca711664faacdbfddd01de606ab97fe6690e8a16de74e",
    "Bulbul/ScenarioReader.cs": "a7a028293b9262d6e0400e40482a5beae54706e8943b77c31cac4ef7160addb2",
    "Bulbul/HeroineService.cs": "5dc8759387c99ba937aea1f8df36d34d4974ea31a4e2670db32cf35060a8d87e",
    "Bulbul/RoomGameManager.cs": EXTRA_SOURCES["RoomGameManager.cs"],
    "Bulbul/FacilityClickHeroine.cs": "f52b093990f1d78001d4443b363f129c422ffef1edb8956e942238fe398ec0d8",
    "AchievementService.cs": "39f0ca193fde0e89ee375d93317db6ec7c109ae386bfbb747ae70e785e6c3811",
    "GamePlayingDefectDirection.cs": "118704dd4d6146f48cbbbad0af746e8a6a9f6337bb787cab196755909be894aa",
    "Bulbul/BirthdayUtility.cs": "562123b935e2a480d734cdcdb1a5721fb06a99b04ffb6b43c5d9e5e3f84bfa12",
    "Bulbul/LimitedTimeEventPlayerBirthday.cs": "744261756651af865f6f453016db84d98974608cb88651b63db29140f73e8eb4",
    "Bulbul/LimitedTimeEventAprilFool2026.cs": "a3274abc89410b1532904704dce27ae21ccd71dee2db4f843c4efc8994d2a4be",
    "Bulbul/LimitedTimeEventChristmas2025.cs": "43fcb4c5a40c0d37fd4abb2998317efaddc5d1d31d42d17c79e136a14f8e7d72",
}
AWARDS = ("SMALL_TALK_HEATSTROKE", "SMALL_TALK_GALAXY_EXPRESS", "SMALL_TALK_CAT_HEADPHONE", "SMALL_TALK_CHICADA")
COUNTS = (6, 6, 8, 6, 7, 20, 6)
HAIR = ("hair-with-accessories", "hair-cloudy-model", "hair-night-model")


def headphone_model(model):
    matches = [node for node in model["nodes"] if node.get("name") == "m_Headphone_cat"]
    node = single(matches, "cat headphone model")
    mesh = node.get("mesh")
    require(type(mesh) is int and 0 <= mesh < len(model["meshes"]) and model["meshes"][mesh]["primitives"],
            "Missing cat headphone mesh")


def chapter_data(source, dev):
    checked(local_input(source, "Assets/Plugins/DOTween.dll"),
            "1dd0eb3466f185d088713109fe853bfa8832876f828d56961f227d82cd86be26")
    for name, pin in SOURCES.items():
        checked(local_input(source, "Assets/Scripts/Assembly-CSharp/" + name), pin)
    story, _, names = source_inputs(source, dev)
    catalog = dev / "audio-catalog/audio-catalog.json"
    native = dev / "audio-playback/native-audio-report.json"
    selection, _ = content(source, dev / "source-lock/story-inventory.json", catalog, native)
    rules = selection["rules"]
    route = [item["group"] for item in rules]
    require(selection["interval"] == 600 and route == [f"smalltalk_{i:02d}" for i in range(1, 8)]
            and all(r["timing"] in ("Break", "GameStartAndBreak") and 0 <= r["seen"] <= r["unseen"] <= 100
                    for r in rules), "Unexpected conversation lottery")
    chapters, media = compile_smalltalk_chapters(story, names, load(catalog)["slots"], load(native)["files"], route)
    recordings = {"assets/" + row["asset"]: row["sha256"] for row in media}
    rows = [row for c in chapters for row in c["commands"]]
    text = [row for row in rows if row["command"] == "Text"]
    require(tuple(len(c["commands"]) for c in chapters) == COUNTS and [r["row"] for r in rows] == list(range(1201, 1260))
            and len(media) == len(recordings) == len(text) == 45
            and [(row["row"], row["look"]["ease"]) for row in rows if row.get("look", {}).get("ease")] == [(1218, 2)]
            and all(r.get("asset") and "assets/" + r["asset"] in recordings and r["frames"] > 0
                    and r["translations"].keys() == LANGUAGES and all(v.strip() for v in r["translations"].values())
                    for r in text), "Unexpected small talk transcript or recording")
    return dict(chapters=chapters, rules=rules, interval=selection["interval"],
                awards=dict(zip(route[:4], AWARDS)), catHeadphones=True), recordings


def bind(program, config):
    def edit(old, new):
        nonlocal program
        require(program.count(old) == 1, "Missing or ambiguous conversation binding: " + old[:48])
        program = program.replace(old, new)

    poses = single([s for s in program.splitlines() if s.startswith("local joinedStoryMotions = ")], "story body")
    for chapter in config["chapters"]:
        for row in chapter["commands"]:
            n = row.get("bodyMotion", -1)
            require((n == -1 or f'["{n}"]=' in poses) and -1 <= row.get("faceMotion", -1) < 20,
                    "Unknown short conversation motion")
    # Retain the installed expression publisher and sample its LookScale layer
    # with the same easing code as the authored track player.
    face = (EXAMPLES / "story-face.lua").read_text(encoding="utf8")
    start = program.index("function gaze:select(target, seconds)")
    end = program.index("return gaze\nend", start)
    segment = face[face.index("function gaze:select("):face.index("function gaze:sample(")]
    edit(program[start:end], "\n".join(line.lstrip() for line in segment.splitlines()) + "\n")
    edit("""assert(row.look.ease == 0 and row.look.scale >= 0 and row.look.seconds >= 0)
gaze:select(row.look.scale, row.look.seconds)""", "gaze:select(row.look.scale, row.look.seconds, row.look.ease)")
    source = (EXAMPLES / "smalltalk.lua").read_text(encoding="utf8")
    selector = "function new_break_smalltalk_selector"
    start, end = source.index(selector), source.index("function new_room_smalltalk(")
    require(selector not in program and "function room_timestamp_seconds(" in program
            and "local roomInteractionAchievements" in program, "Expected room voice bindings")
    gate = Path(__file__).with_name("room_smalltalk_gate.lua").read_text(encoding="utf8")
    edit("function new_story_progress(host, chapters)",
         source[start:end] + gate + "\nfunction new_story_progress(host, chapters, talks)")
    edit("local authored = {}", "local authored = {}\nif talks then talks:register(authored) end")
    edit("return saved, played\nend", """return saved, played
end
function progress:history()
    local _, played = read()
    return played
end""")
    edit("function progress:canStart(chapter, level, replay)", """function progress:canStart(chapter, level, replay)
if chapter.category == 23 then return not replay and talks and talks:canStart(chapter) end""")
    edit("if played[chapter.group] then return true end", """if played[chapter.group] then return true end
if chapter.category == 23 and (not talks or not talks:award(chapter)) then return false end""")
    edit("currentLevel, presentation, labels)\nlocal progress = new_story_progress(host, chapters)",
         "currentLevel, presentation, labels, talks)\nlocal progress = new_story_progress(host, chapters, talks)")
    edit("function driver:begin(chapter, replay)", """function driver:begin(chapter, replay)
if chapter.category == 23 then talks:begin(chapter) end""")
    edit("function driver:finish(chapter, replay, completed)", """function driver:finish(chapter, replay, completed)
if chapter.category == 23 then talks:finish(chapter, completed) end""")
    anchor = "if not available then return false end"
    first, last = program.index("function player:update(dt, available, languageChanged)"), program.index("function new_story_music(")
    body = program[first:last]
    require(body.count(anchor) == 1, "Unexpected story menu")
    edit(body, body.replace(anchor, anchor + """
local short = talks and talks:choose(function() return progress:history() end)
if short then
    assert(story:start(short, level, false, true))
else""").replace('if story:state() == "idle" then return false end', 'end\nif story:state() == "idle" then return false end'))
    edit("return new_story_player(host, chapters, dialogue, language, level, presentation, labels)",
         """local talks = chapters == room_story_chapters and new_room_conversation_gate(host, datasets.responses.smallTalk)
return new_story_player(host, chapters, dialogue, language, level, presentation, labels, talks)""")
    return program


def verify(inventory, files):
    require("restVoices" in inventory, "Short conversations require the room clock and voice bindings")
    return verify_pack(inventory, files, "smallTalkVoices", 45, VOICE_PIN)


def assemble(original, dev, sources, edits, mounted):
    config, recordings = chapter_data(original, dev)
    for name in HAIR:
        key = HERO + name + ".gltf"
        headphone_model(edits[key] if key in edits else load(sources[key]))
    key = table_file("responses")
    result = dict(edits)
    result[key] = deepcopy(edits[key])
    responses = result[key]["value"]
    require("selfTalk" in responses and "smallTalk" not in responses, "Unexpected voice controller")
    responses["smallTalk"] = config
    result[TIMER] = bind(edits[TIMER], config)
    return attach_pack(dev, sources, result, mounted, recordings, 45, VOICE_PIN)
