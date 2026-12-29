"""Bind the three purchase-gated episodes to the room's chapter queue and replay menu."""

from copy import deepcopy
from pathlib import Path

from .room_desk_book import local_input
from .room_environment_shop import CATALOG, CATALOG_HASH, WALLET
from .room_main_story import BUTTON, LANGUAGES, REPLAY
from .room_parity_audit import checked, load, require
from .room_phase_voice import attach_pack, single, verify_pack
from .room_picture_pack import TIMER, source_inputs
from .room_script_data import table_file
from .story_chapters import compile_extra_chapters

PIN = "d8fa1b5c442e863b7bdf2b746b4af5bd31ca55e72cdcae80810c886471c86def"
SOURCES = {
    "RoomGameManager.cs": "d4e7f90ebff414671269a8933d3b7fcb1b4f38390871bdadbcf8e6e20a50bf2c",
    "EnvironmentController.cs": "df04d71c3128239a374631390ff9ce36b1379f047159d4f8248e755347f01a4e",
    "ScenarioGroupMasterWrapper.cs": "d3a8b63f67f338d4e056b9a72f1334f323d2a587eeacfa76a0c8ac72dc5e4a76",
}
EPISODES = (("extra_01", "Jellyfish", 1148, 15, "Spoon", "Day"),
            ("extra_02", "City", 1163, 25, "Spoon", "Night"),
            ("extra_03", "Aurora", 1188, 13, "Second Hand", "Night"))


def replace(text, old, new):
    require(text.count(old) == 1, "Missing or ambiguous chapter binding: " + old[:55])
    return text.replace(old, new)


def prepare_chapters(story, names, catalog, native, prices):
    selected = [item[0] for item in EPISODES]
    gates = {g["ID"]: g for g in story["groups"] if g["Scenario"] == "24"}
    require(list(gates) == selected, "Unexpected order of extra episodes")
    chapters, clips = compile_extra_chapters(story, names, catalog, native, selected)
    for i, (chapter, (group, item, start, count, bgm, sky)) in enumerate(zip(chapters, EPISODES), 1):
        rule = gates[group]
        rows = chapter["commands"]
        require(rule["ContentType"] == "PurchaseEnvironment" and rule["Arg1"] == item and item in prices
                and rule["UnlockStoryEpisode"] == "None" and chapter["group"] == group
                and chapter["episode"] == i and chapter["unlockLevel"] == 0
                and [r["row"] for r in rows] == list(range(start, start + count)),
                "Unexpected purchase gate or command order")
        require([r["command"] for r in rows[:3]] == ["PlayBGM", "ChangeWindowView", "ChangeWindowView"]
                and rows[0]["arguments"] == [bgm, "0.6", "0", "0"]
                and [r["arguments"] for r in rows[1:3]] == [[x, "1", "0", "0"] for x in (sky, item)]
                and [r["arguments"] for r in rows if r["command"] == "ChangeLayout"]
                == ([["Pc", "0", "0", "0"]] if item == "City" else []), "Unexpected extra scene")
        labels = [chapter["title"], chapter["subtitle"]]
        for row in rows:
            if row["command"] == "Text":
                require(row["sampleRate"] == 48000 and row["frames"] > 0 and row["voice"], "Unvoiced extra line")
                labels.append(row["translations"])
        require(all(text.keys() == LANGUAGES and all(v.strip() for v in text.values()) for text in labels),
                "Missing extra dialogue translation")
        chapter["purchase"] = item
    recordings = {"assets/" + clip["asset"]: clip["sha256"] for clip in clips}
    require(len(clips) == len(recordings) == 36 and recordings.keys() ==
            {"assets/" + r["asset"] for c in chapters for r in c["commands"] if r["command"] == "Text"},
            "Unexpected extra recordings")
    return chapters, recordings


def extend_log(entry, markup):
    result = deepcopy(entry)
    keys = result["runtime"]["input"]
    previous = REPLAY + "37"
    names = [REPLAY + str(n) for n in (38, 39, 40)]
    require(previous in keys and all(k not in keys and k not in markup for k in names), "Duplicate extra log entry")
    keys.update({name: [] for name in names})
    return result, replace(markup, BUTTON.format(previous), "\n".join(BUTTON.format(k) for k in [previous, *names]))


def bind(program, chapters):
    def declaration(key):
        return single([row for row in program.splitlines() if row.startswith("local " + key + " = ")], key)

    bindings = declaration("joinedStoryMotions")
    music = declaration("opening_tracks")
    windows = single([row for row in program.splitlines() if row.strip().startswith("local source_window_rules = ")],
                     "story window references")
    require('["Pc"]=' in declaration("story_desk_poses"), "Missing PC layout")
    for chapter in chapters:
        require('"' + chapter["purchase"] + '"' in windows
                and '["' + chapter["commands"][0]["arguments"][0] + '"]=' in music, "Missing environment or track")
        for row in chapter["commands"]:
            value = row.get("bodyMotion", -1)
            require((value == -1 or f'["{value}"]=' in bindings) and -1 <= row.get("faceMotion", -1) < 20,
                    "Unknown extra motion")

    def edit(old, new):
        nonlocal program
        program = replace(program, old, new)

    anchor = "function new_story_progress(host, chapters)"
    gate = Path(__file__).with_name("room_extra_gate.lua").read_text(encoding="utf8")
    ledger = WALLET.read_text(encoding="utf8")
    require("function new_room_wallet(" not in program, "Duplicate chapter ledger")
    edit("local room_story_chapters = datasets.chapters\n", "local room_story_chapters = datasets.chapters.main\n")
    edit(anchor, ledger + "\n" + gate + "\n" + anchor)
    edit("local authored = {}", """local authored = {}
local extra = new_room_extra_gate(host, chapters, authored)
function progress:logChapters() return extra and extra.log or chapters end""")
    # A level-locked main chapter blocks later main chapters, not eligible extras.
    edit("""if level >= chapter.unlockLevel then return chapter end
return nil
end
end
end""", """if level >= chapter.unlockLevel then return chapter end
break
end
end
if extra then return extra:next(played) end
end""")
    edit("function progress:canStart(chapter, level, replay)", """function progress:canStart(chapter, level, replay)
if chapter.category == 24 and (not extra or not extra:owns(chapter)) then return false end""")
    edit("function progress:complete(chapter)", """function progress:complete(chapter)
if chapter.category == 24 and (not extra or not extra:owns(chapter)) then return false end""")
    edit("local replayEntries = {}", "local replayEntries = {}\nlocal logChapters = progress:logChapters()")
    edit("for index in ipairs(chapters) do visible(replayName(index), false) end",
         "for index in ipairs(logChapters) do visible(replayName(index), false) end")
    edit("if #chapters > pageSize then", "if #logChapters > pageSize then")
    edit("for index, chapter in ipairs(chapters) do\nif available and progress:canStart",
         "for index, chapter in ipairs(logChapters) do\nif available and progress:canStart")
    edit("story:start(chapters[index], level, true, true)", "story:start(logChapters[index], level, true, true)")
    # The purchase is committed by a separate entity. Read it after its update.
    edit("lastLevel, lastAvailable = level, available\nend\nif not available then return false end",
         """lastLevel, lastAvailable = level, available
end
if host:pressed("ambient-purchase-confirm") then lastAvailable = nil end
if not available then return false end""")
    return program


def verify(inventory, files):
    require("environmentShop" in inventory, "Extra chapters require the purchase ledger")
    return verify_pack(inventory, files, "extraVoices", 36, PIN)


def assemble(original, dev, sources, edits, mounted):
    from .room_graphics_live import ENTRY, UI
    for name, pin in SOURCES.items():
        checked(local_input(original, "Assets/Scripts/Assembly-CSharp/Bulbul/" + name), pin)
    rules = local_input(dev, CATALOG)
    checked(rules, CATALOG_HASH)
    prices = {name: [r["cost"], ""] for name, r in load(rules)["environment"].items() if r["policy"] == "purchase"}
    require(len(prices) == 7, "Unexpected environment price catalog")
    story, _, names = source_inputs(original, dev)
    chapters, recordings = prepare_chapters(story, names, load(dev / "audio-catalog/audio-catalog.json")["slots"],
                                            load(dev / "audio-playback/native-audio-report.json")["files"], prices)
    key = table_file("chapters")
    main = edits[key]["value"]
    require(isinstance(main, list) and len(main) == 37 and main[-1]["group"] == "later_03", "Unexpected main route")
    result = dict(edits)
    result[key] = dict(schemaVersion=1, value=dict(main=main, extra=chapters, prices=prices))
    result[TIMER] = bind(edits[TIMER], chapters)
    result[ENTRY], result[UI] = extend_log(edits[ENTRY], edits[UI])
    return attach_pack(dev, sources, result, mounted, recordings, 36, PIN)
