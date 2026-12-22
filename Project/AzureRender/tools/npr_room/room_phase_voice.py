"""Connect work and break dialogue to the mounted Room graphs and timetable."""

from copy import deepcopy
import hashlib
import math
from pathlib import Path

from .build_voice_room import REST_CUE_TYPES, REST_TYPES, WORK_TYPES, phase_responses
from .room_desk_book import local_input
from .room_main_story import voice_metadata
from .room_parity_audit import checked, load, require
from .room_picture_pack import HERO, TIMER, VOICE
from .room_script_data import LIBRARY, encode, localized, table_file, voice_line


EXTRA_COUNT = 93
EXTRA_LOCK = "8407b11e2fd6a4240f5e27a3cbb08456050f1cd42a25680748dae395a08198ea"
ALL_LOCK = "6d4ef6d5e10d28a78a6e23304d6414a1d5ef29f82895506bccc4993eaa42826c"
EXAMPLE = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/room-voice.lua"
BODY = HERO + "native-layers-body-with-novel.json"
TIMER_HASH = "82041f3c2cf63853ce1b411405f2a1d214ed5c89ffae73c3e501a209e1022bc8"
VOICE_HASH = "b2d9802e399e7e630f9a210cfd1ca1b1b93b8cad60620f93ff74c2ffd07f95d0"

# The room already contains both clips of the yawn. Its event track and native
# timeline remain authoritative, including its blend and the second clip.
MOTIONS = {
    "66": ("room-body-state-1102391225667286877", "771b3b1819db6414492730e03978dd22", None),
    "72": ("room-body-state-1102566389953100910", "5644f4198a747684cbd464341133c5f9",
           "room-body-state-1102504506843557392"),
}

PHASE_BINDINGS = """local roomInteractionAchievements
local responses = datasets.responses.idle
local work_responses = datasets.responses.work
local rest_responses = datasets.responses.rest
do
    for _, rows in pairs(rest_responses) do
        for _, row in ipairs(rows) do
            if row.bodyMotion then
                row[1], row[2], row[3] = row.asset, row.text, row.seconds
            end
        end
    end
end"""


def single(items, what):
    require(len(items) == 1, "Missing or ambiguous " + what)
    return items[0]


def native_motion(graph, model, state, source, end=None):
    def clip(name):
        item = single([s for s in graph["states"] if s["name"] == name], "voice state " + name)
        idx = item["clip"]
        require(item["loop"] is False and type(idx) is int and 0 <= idx < len(model["animations"]),
                "Invalid dialogue clip")
        duration = max(model["accessors"][row["input"]]["max"][0]
                       for row in model["animations"][idx]["samplers"])
        require(math.isfinite(duration) and duration > 0, "Invalid dialogue duration")
        return idx, duration

    idx, seconds = clip(state)
    track = single([r for r in graph["eventTracks"] if r["clip"] == idx], "voice event track")
    cue = single([e for e in track["events"] if e["name"] == "PlayPomodoroVoice"], "voice cue")
    require(track["duration"] == seconds and cue["source"] == source and cue["intParameter"] == 1
            and 0 <= cue["seconds"] <= seconds, "Unexpected voice event")
    edges = [r for r in graph["timeline"] if r["from"] == state]
    if end:
        edge = single(edges, "dialogue transition")
        require(edge["to"] == end and edge["publishState"] is True and edge["afterSeconds"] == seconds
                and edge["startSeconds"] == 0 and edge["blendSeconds"] == .05
                and not any(r["from"] == end for r in graph["timeline"]), "Unexpected voice transition")
        seconds += clip(end)[1]
    else:
        require(not edges, "Unexpected follow-up motion")
    return dict(state=state, seconds=seconds, cues={"1": cue["seconds"]})


def line(row):
    if "animationCue" not in row:
        return voice_line(row)
    return dict(asset="assets:/" + row["asset"], text=localized(row["translations"]),
                seconds=row["frames"] / row["sampleRate"], bodyMotion=row["bodyMotion"],
                animationCue=row["animationCue"], speakBeforeMotion=row["speakBeforeMotion"])


def phases(story, catalog, native, motions):
    result, files, groups, timed = {}, {}, set(), []
    for name, types, count in (("work", WORK_TYPES, 43), ("rest", {**REST_TYPES, **REST_CUE_TYPES}, 51)):
        pools, clips = phase_responses(story, catalog, native, types)
        require(sum(len(pool) for pool in pools.values()) == count, "Unexpected dialogue edition")
        result[name] = {key: list(map(line, rows)) for key, rows in pools.items()}
        for rows in pools.values():
            for row in rows:
                groups.add(row["group"])
                if "animationCue" in row:
                    identity = str(row["bodyMotion"])
                    timed.append(identity)
                    require(name == "rest" and str(row["animationCue"]) in motions[identity]["cues"],
                            "Unbound dialogue animation")
        files.update({"assets/" + item["asset"]: item["sha256"] for item in clips})
    require(len(groups) == len(files) == 94 and len(timed) == 5 and set(timed) == {"59", "65", "66", "72"},
            "Missing work or break response")
    check_lock(files, ALL_LOCK)
    return result, files


def check_lock(files, expected):
    digest = "\n".join(key + " " + files[key] for key in sorted(files))
    require(hashlib.sha256(digest.encode("ascii")).hexdigest() == expected, "Dialogue audio set mismatch")


def bind_captions(markup):
    """Give noninteractive speech the timer's clearance above the music controls."""
    names = ("room-voice-caption", "room-choice-caption", "timer-voice-caption")
    for name in names:
        marker = f'<div id="{name}" style="display: none;">'
        require(markup.count(marker) == 1, "Missing or changed caption surface")
        markup = markup.replace(marker, f'<div id="{name}" role="status" style="display: none;">')
    anchor = "#timer-voice-caption {\n    bottom: 13.5vh;"
    require(markup.count(anchor) == 1, "Missing timer caption layout")
    return markup.replace(anchor, """#room-voice-caption, #room-choice-caption, #timer-voice-caption {
    box-sizing: border-box; width: 54%; left: 23%; padding: 1.2vh 2vh;
    color: white; font-size: 2.4vh; line-height: 3.3vh; z-index: 8;
    white-space: pre-wrap; word-break: break-word;
    bottom: 13.5vh;""")


def bind_voice(program):
    def block(start, end, digest):
        require(program.count(start) == program.count(end) == 1, "Missing Room dialogue controller")
        text = program[program.index(start):program.index(end)]
        require(hashlib.sha256(text.encode()).hexdigest() == digest, "Unexpected Room dialogue controller")
        return text

    def edit(text, old, new):
        require(text.count(old) == 1, "Expected one dialogue binding: " + old)
        return text.replace(old, new)

    old = block("function new_room_voice(translate)", "function new_work_choice(", VOICE_HASH)
    base = block("function new_timer_voice_action", "local room_language_config = ", TIMER_HASH)
    # Keep the installed source-event bridge. Timed clicks share the original
    # queue and the animation-event fallback with automatic timer announcements.
    timer = edit(base, "local line = bank:take(scenario)", """return self:playLine(bank:take(scenario), restore)
end

function controller:playLine(line, restore)
if action then return false end""")
    timer = edit(timer, "audio:audio_play()", "action.voiceFailed = not audio:try_audio_play()")
    timer = edit(timer, '''host:ui_text("timer-voice-line", translate(action.line.text))
host:ui_visible("timer-voice-caption", true)''', '''local caption = translate(action.line.text)
host:ui_text("timer-voice-line", caption)
host:ui_visible("timer-voice-caption", caption ~= "")''')
    timer = edit(timer, "local complete = not audio:audio_playing() and audio:audio_position() >= action.line.seconds",
                 """local complete = action.voiceFailed and action.voiceElapsed >= action.line.seconds
or not action.voiceFailed and not audio:audio_playing() and audio:audio_position() >= action.line.seconds""")
    timer = edit(timer, "local sourceCues = motion and room_source_voice_tracks[motion.state]",
                 "local sourceCues = motion and (motion.sourceCues or room_source_voice_tracks[motion.state])")
    require(program.count('timerVoice:playLine(line, "idle")') == 1
            and program.count('languageChanged, phase == "work", phase == "break")') == 1,
            "Incomplete phase voice callbacks")
    program = edit(program, base, timer)
    program = edit(program, old, EXAMPLE.read_text(encoding="utf-8").rstrip() + "\n\n")
    # The assembled interaction module keeps its factory local. Make it visible
    # to both dialogue closures without exporting it or enabling platform calls.
    factory = "new_room_achievements and new_room_achievements(timer)"
    require(program.count(factory) == 2, "Missing dialogue achievement bindings")
    program = program.replace(factory, "roomInteractionAchievements(timer)")
    program = edit(program, "local roomInteractionAchievements = (function()",
                   "roomInteractionAchievements = (function()")
    return edit(program, "local responses = datasets.responses", PHASE_BINDINGS)


def verify(inventory, files):
    return verify_pack(inventory, files, "phaseVoices", EXTRA_COUNT, EXTRA_LOCK)


def verify_pack(inventory, files, field, count, pin):
    names = inventory[field]
    require(inventory.get("scriptTables") is True and type(names) is list and len(names) == count
            and all(type(name) is str and name.startswith("assets/voice/") and VOICE.fullmatch(name)
                    for name in names) and sorted(set(names)) == names, "Unexpected dialogue inventory")
    extra = set(names) | {name + ".azmeta" for name in names}
    overrides = inventory["overrides"]
    require(len(overrides) == len(set(overrides)) and extra <= set(overrides) <= files.keys(),
            "Missing dialogue audio or metadata")
    check_lock({name: files[name] for name in names}, pin)
    for name in names:
        require(files[name + ".azmeta"] == hashlib.sha256(encode(voice_metadata(name))).hexdigest(),
                "Dialogue audio identifier changed")
    return dict(inventory, overrides=sorted(set(overrides) - extra)), {
        key: value for key, value in files.items() if key not in extra}


def assemble(dev, sources, edits, mounted):
    from .room_graphics_live import LEVEL, UI

    def document(name):
        return edits[name] if name in edits else load(sources[name])

    graph = document(BODY)
    model = document(HERO + "body-with-novel.gltf")
    level = document(LEVEL)
    parts = {n["id"]: n["components"]["azure.animator"]["data"]["asset"] for n in level["nodes"]
             if n["id"].startswith("heroine-")}
    require(len(parts) == 7 and parts.get("heroine-body") == BODY.replace("assets/", "assets:/"),
            "Unexpected Room body binding")
    for path in set(parts.values()):
        layer = document(path.replace("assets:/", "assets/"))
        require(all(layer[key] == graph[key] for key in ("states", "timeline", "branches")), "Split dialogue pose")
    result = dict(edits)
    timer_key, response_key = table_file("timer"), table_file("responses")
    result[timer_key] = deepcopy(edits[timer_key])
    motions = result[timer_key]["value"]["motions"]
    require(not motions.keys() & MOTIONS.keys(), "Duplicate phase motion")
    for key, parameters in MOTIONS.items():
        motion = native_motion(graph, model, *parameters)
        motion["sourceCues"] = [True]
        motions[key] = motion
    pools, recordings = phases(load(dev / "source-lock/story-inventory.json"),
                               load(dev / "audio-catalog/audio-catalog.json")["slots"],
                               load(dev / "audio-playback/native-audio-report.json")["files"], motions)
    result[response_key] = dict(schemaVersion=1, value=dict(idle=edits[response_key]["value"], **pools))
    result[TIMER] = bind_voice(edits[TIMER])
    result[UI] = bind_captions(edits[UI])
    return attach_pack(dev, sources, result, mounted, recordings, EXTRA_COUNT, EXTRA_LOCK)


def attach_pack(dev, sources, edits, mounted, recordings, count, pin, limit=4 * 1024**2):
    """Add only recordings absent from the base game and other installed packs."""
    result = dict(edits)
    require(sum(len(encode(v)) for k, v in result.items() if k.endswith(".azluadata")) <= 4 * 1024**2
            and len(encode(result[LIBRARY])) + len(result[TIMER].encode()) <= 1024**2, "Dialogue budget exceeded")
    audio = {}
    ids = {load(path)["id"] for key, path in sources.items() if key.endswith(".azmeta")}
    ids.update(value["id"] for key, value in edits.items() if key.endswith(".azmeta"))
    for name, digest in recordings.items():
        sidecar = name + ".azmeta"
        if name in mounted:
            meta = edits[sidecar] if sidecar in edits else load(sources[sidecar])
            require(mounted[name] == digest and meta == voice_metadata(name), "Voice identity collision")
            continue
        require(name not in result and sidecar not in result and sidecar not in mounted and Path(name).stem not in ids,
                "Dialogue asset collision")
        ids.add(Path(name).stem)
        path = local_input(dev, "audio-catalog/media/" + digest + ".ogg")
        checked(path, digest)
        result[sidecar] = voice_metadata(name)
        audio[name] = path, digest
    require(len(audio) == count and sum(path.stat().st_size for path, _ in audio.values()) <= limit,
            "Unexpected dialogue storage")
    check_lock({name: digest for name, (_, digest) in audio.items()}, pin)
    return result, audio
