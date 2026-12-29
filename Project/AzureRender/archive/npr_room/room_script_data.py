"""Build per-entity Lua data tables from the local, verified Room catalogs."""

from copy import deepcopy
import hashlib
import json
from uuid import NAMESPACE_URL, uuid5

from .build_voice_room import idle_responses
from .choice_story import choice_program
from .room_language import FIELDS
from .room_parity_audit import checked, load, require
from .room_picture_pack import TIMER, source_inputs
from .story_chapters import compile_chapters, main_chapters


LIBRARY = "assets/room-content.azlualibs"
MOTION_LOCK = "e3255859c24c9dd62e843eba84f8c3b7c02991c9223c4c802d1b540ef108d6cc"
TIMER_LOCK = "e1383d4cd4603a46472874542038dda34ed9aaac287cfa21cdb31006cadbf73f"
# These four ranges belong to the reviewed main route. Replacing an unfamiliar
# block would silently drop custom commands, so an edited controller fails closed.
BLOCKS = {
    "chapters": ("local room_story_chapters = ", "local opening_tracks = ",
                 "d67f0a749f5420e3dfbfbcb47b580c049ac490e207cc72971d6ccda91373d25f"),
    "timer": ("local timer_voice_program = {", "function timer_voice_scenario",
              "bc5cb3fc0b05c3ce717b67f1ea23fdb2f06f7af1382b79cb1e3a27f89c633a29"),
    "responses": ("local responses = {", "local work_choice_parameters = ",
                  "00ca1bc0a09c52cf643b03b8d7a01c64e6eec5202681c644ce471f95fbeea6b7"),
    "choices": ("local work_conversations = {", 'function new_room_language(config)\nlocal host = self\nlocal slot = "room-language"',
                "42f2a5683ce5938f83e750a04be95e065c4fe45790e9aff5987cfbe69a51ec83"),
}

# JSON distinguishes ordered arrays from objects with string keys. Only the
# selector IDs, motion IDs and cue IDs (including cue zero) are numeric maps.
TIMER_BINDING = """local timer_voice_program = datasets.timer
do
    local function numbered(values)
        local out = {}
        for k, v in pairs(values) do out[assert(tonumber(k))] = v end
        return out
    end
    local program = timer_voice_program
    program.motions = numbered(program.motions)
    program.groups = numbered(program.groups)
    for _, motion in pairs(program.motions) do motion.cues = numbered(motion.cues) end
end"""


def localized(labels):
    return [labels[key] for key in FIELDS]


def voice_line(row):
    return ["assets:/" + row["asset"], localized(row["translations"]),
            row["frames"] / row["sampleRate"], row["delay"], row["hold"]]


def cue_line(row):
    return dict(asset="assets:/" + row["asset"], localization=row["localization"],
                text=localized(row["translations"]), seconds=row["frames"] / row["sampleRate"],
                bodyMotion=row["bodyMotion"], animationCue=row["animationCue"],
                speakBeforeMotion=row["speakBeforeMotion"])


def timer_data(timer, motions):
    require(motions["sourceSHA256"] == TIMER_LOCK and motions["motions"].keys() == timer["motions"].keys(),
            "Timer motion edition mismatch")
    tracks = {key: {field: row[field] for field in ("state", "seconds", "cues")}
              for key, row in motions["motions"].items()}
    groups = {key: [cue_line(row) for row in rows] for key, rows in timer["groups"].items()}
    for keys in [groups, tracks, *(row["cues"] for row in tracks.values())]:
        require(all(key.isascii() and key.isdecimal() and str(int(key)) == key for key in keys),
                "Non-canonical numeric map in timer catalog")
    return dict(rules=timer["selectors"], groups=groups, motions=tracks)


def content(original, dev, files):
    story, _, commands = source_inputs(original, dev)
    catalog = load(dev / "audio-catalog/audio-catalog.json")["slots"]
    playback = load(dev / "audio-playback/native-audio-report.json")["files"]
    chapters, media = compile_chapters(story, commands, catalog, playback, main_chapters(story["groups"], 36))
    choices, responses = choice_program(story, catalog, playback)
    idle, voices = idle_responses(story, catalog, playback)
    timer_file = dev / "source-lock/timer-voice-motions.json"
    motion_file = dev / "room-all-timer-motions/timer-motion-receipt.json"
    checked(timer_file, TIMER_LOCK)
    checked(motion_file, MOTION_LOCK)
    timer = load(timer_file)
    require((len(chapters), sum(len(c["commands"]) for c in chapters), len(choices), len(idle),
             sum(map(len, timer["groups"].values()))) == (37, 1148, 20, 23, 190),
            "Unexpected Room content edition")
    for item in [*media, *responses, *voices, *timer["media"]]:
        require(files.get("assets/" + item["asset"]) == item["sha256"], "Unbound voice: " + item["asset"])
    return dict(chapters=chapters, timer=timer_data(timer, load(motion_file)),
                responses=[voice_line(item) for item in idle],
                choices=[[voice_line(item["intro"]), [[localized(option["label"]), voice_line(option["response"])]
                                                      for option in item["options"]]] for item in choices])


def controller(program):
    for name, (start, stop, digest) in BLOCKS.items():
        require(program.count(start) == program.count(stop) == 1, "Ambiguous script data region: " + name)
        first, after = program.index(start), program.index(stop)
        block = program[first:after]
        require(hashlib.sha256(block.encode()).hexdigest() == digest, "Modified script data region: " + name)
        declaration = TIMER_BINDING if name == "timer" else start.partition(" = ")[0] + " = datasets." + name
        program = program[:first] + declaration + "\n" + program[after:]
    return program


def table_file(name):
    return "assets/room-" + name + ".azluadata"


def manifest(names):
    return dict(schemaVersion=2, libraries=[], tables=[
        dict(name=name, asset=table_file(name).replace("assets/", "assets:/")) for name in sorted(names)])


def metadata(name):
    return dict(schemaVersion=1, id=str(uuid5(NAMESPACE_URL, "azure-room:/" + name)),
                settings=dict(retainSourceSnapshot=False))


def encode(data):
    return json.dumps(data, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()


def bind(level, program, tables, existing):
    require(tables.keys() == BLOCKS.keys(), "Incomplete Room table set")
    level = deepcopy(level)
    clients = [node["components"]["azure.script"] for node in level["nodes"] if node["id"] == "room-timer"]
    require(len(clients) == 1 and clients[0].get("version") == 1
            and clients[0]["data"].get("asset") == "assets:/pomodoro.lua"
            and "librarySet" not in clients[0]["data"], "Unexpected timer controller")
    clients[0]["version"] = 2
    clients[0]["data"]["librarySet"] = LIBRARY.replace("assets/", "assets:/")
    assets = {table_file(key): dict(schemaVersion=1, value=value) for key, value in tables.items()}
    require(sum(len(encode(item)) for item in assets.values()) <= 4 * 1024**2, "Table budget exceeded")
    assets[LIBRARY] = manifest(tables)
    require(len(encode(assets[LIBRARY])) + len(program.encode()) <= 1024**2, "Lua source budget exceeded")
    assets.update({name + ".azmeta": metadata(name) for name in list(assets)})
    require(not assets.keys() & existing, "Script data asset collision")
    return level, assets


def assemble(original, dev, edits, files):
    from .room_graphics_live import LEVEL
    tables = content(original, dev, files)
    program = controller(edits[TIMER])
    level, assets = bind(edits[LEVEL], program, tables, files.keys() | edits.keys())
    return {**edits, **assets, LEVEL: level, TIMER: program}


def verify(inventory, files):
    """Verify the extension before delegating the underlying edition to the legacy checker."""
    require(inventory.get("scriptTables") is True and inventory.get("storyWindows") is True,
            "Script tables require an assembled main story")
    assets = {LIBRARY, *(table_file(name) for name in BLOCKS)}
    expected = assets | {name + ".azmeta" for name in assets}
    overrides = inventory["overrides"]
    require(len(overrides) == len(set(overrides)) and expected <= set(overrides) <= files.keys(),
            "Missing script data input")
    for name in assets:
        require(files[name + ".azmeta"] == hashlib.sha256(encode(metadata(name))).hexdigest(),
                "Changed script data identifier")
    require(files[LIBRARY] == hashlib.sha256(encode(manifest(BLOCKS))).hexdigest(),
            "Unexpected script data bindings")
    return dict(inventory, overrides=sorted(set(overrides) - expected)), {
        key: value for key, value in files.items() if key not in expected}
