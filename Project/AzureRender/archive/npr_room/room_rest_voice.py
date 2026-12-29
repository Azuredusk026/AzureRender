"""Assemble the original monologues and share the room's facial and body layers."""

from copy import deepcopy
import hashlib
import math
from pathlib import Path

from .build_voice_room import idle_responses
from .room_desk_book import local_input
from .room_language import FIELDS
from .room_parity_audit import checked, load, require
from .room_phase_voice import BODY, HERO, TIMER, attach_pack, line, native_motion, single, verify_pack
from .room_script_data import table_file, voice_line
from .selftalk_room import sources as monologues, timing

EXAMPLES = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
VOICE_PIN = "0b88238acc751df591436daa669f7a9a54911672fdba9d431ad3ef7511e8fd1d"
FACE_PIN = "41b9a87057d5c6fb0fa38037f92bc2fb625181b886184bc4a4a708f89b430ffb"
GRAPH_PIN = "30799bb37e1d92757f94df4ee10a4a12876d2e259c009f4d8214ae75378cbdf6"
TIMING = dict(min=30, max=160, probability=75, limit=4, reset=60)
LABELS = {"title": "ui_setting_audio_selftalk_onoff", "on": "ui_global_on",
          "off": "ui_global_off", "error": "ui_common_error_body"}
HANDS = ("room-body-state-1102056248600188076", "room-body-state-1102695600491528212",
         "room-body-state-1102433013960508438", "room-body-state-1102764702798633219")
SWITCH = "self-talk-filter"


def hands(graph, model):
    """Start on the recorded cue, wait for the held pose and follow the source release branch."""
    start, middle, end, neutral = HANDS

    def clip(name, suffix):
        state = single([s for s in graph["states"] if s["name"] == name], "hand pose")
        idx = state["clip"]
        require(type(idx) is int and 0 <= idx < len(model["animations"]) and state["loop"] is False,
                "Invalid hand pose")
        animation = model["animations"][idx]
        require(animation["name"] == "anim_story_base001_sub_presshands_" + suffix
                and animation["samplers"], "Unexpected hand animation")
        durations = []
        for sampler in animation["samplers"]:
            value = sampler["input"]
            require(type(value) is int and 0 <= value < len(model["accessors"]), "Invalid hand sampler")
            duration = single(model["accessors"][value]["max"], "hand duration")
            require(type(duration) in (float, int) and 0 < duration < 30, "Invalid hand duration")
            durations.append(duration)
        return idx, max(durations)

    def transition(a, b):
        return single([row for row in graph["branches"] if row["from"] == a and row["to"] == b
                       and row["signals"] == ["story-motion-0"]], "hand release")

    enter = single([r for r in graph["timeline"] if r["from"] == start], "hand timeline")
    release, restore = transition(middle, end), transition(end, neutral)
    index, duration = clip(start, "start")
    _, hold = clip(middle, "loop")
    _, finish = clip(end, "end")
    track = single([r for r in graph["eventTracks"] if r["clip"] == index], "hand event track")
    marker = single([e for e in track["events"] if e["name"] == "PlayPomodoroVoice"], "hand cue")
    require(enter["to"] == middle and enter["publishState"] is True and enter["startSeconds"] == 0
            and track["duration"] == duration and enter["blendSeconds"] == .25
            and all(row["once"] is False and row["startSeconds"] == 0 for row in (release, restore))
            and release["afterSeconds"] == 0 and release["blendSeconds"] == .25
            and 0 < restore["afterSeconds"] <= finish and restore["blendSeconds"] == .05
            and marker["source"] == "186b7eb438f5ee5429d50c647c6e299e" and marker["intParameter"] == 1
            and 0 <= marker["seconds"] < enter["afterSeconds"] <= track["duration"], "Unexpected hand motion")
    return dict(state=start, seconds=enter["afterSeconds"] + hold, cues={"1": marker["seconds"]},
                releaseSignal="story-motion-0", releaseSeconds=restore["afterSeconds"] + restore["blendSeconds"])


def make_row(row):
    require(type(row["faceMotion"]) is int and -1 <= row["faceMotion"] < 20
            and type(row["moveMouth"]) is bool, "Unexpected response face")
    require(all(isinstance(row["translations"].get(k), str) and row["translations"][k].strip() for k in FIELDS)
            and type(row["frames"]) is int and type(row["sampleRate"]) is int
            and row["sampleRate"] > 0 and 0 < row["frames"] < 30 * row["sampleRate"], "Invalid response media")
    if "animationCue" in row:
        require(type(row["animationCue"]) is int and row["animationCue"] > 0
                and type(row["bodyMotion"]) is int and row["bodyMotion"] >= 0
                and type(row["speakBeforeMotion"]) is bool, "Invalid response cue")
        return dict(line(row), faceMotion=row["faceMotion"], moveMouth=row["moveMouth"])
    require(row["bodyMotion"] == -1 and all(math.isfinite(row[k]) and 0 <= row[k] <= 30 for k in ("delay", "hold")),
            "Missing response cue or delay")
    return [*voice_line(row), row["faceMotion"], row["moveMouth"]]


def replace(program, old, new):
    require(program.count(old) == 1, "Missing or ambiguous rest dialogue binding: " + old[:48])
    return program.replace(old, new)


def bind(program):
    face = single([s for s in program.splitlines() if s.startswith("local story_face_tracks = ")], "face layer")
    require(hashlib.sha256(face.encode()).hexdigest() == FACE_PIN and "function room_timestamp_seconds(" not in program
            and "local self_talk_config =" not in program, "Unexpected face or calendar bindings")
    # Share immutable tracks only. Each speaker owns the current expression and the blend state.
    program = replace(program, "local selfTalk\n", """local idle_face_tracks = {}
for name, value in pairs(story_face_tracks) do
    if name ~= "look" and name ~= "plank" then idle_face_tracks[name] = value end
end
local selfTalk
""")
    stamp = (EXAMPLES / "smalltalk.lua").read_text(encoding="utf8").partition("function new_break_smalltalk_selector")[0]
    clock = (EXAMPLES / "selftalk.lua").read_text(encoding="utf8")
    binding = Path(__file__).with_name("room_rest_bindings.lua").read_text(encoding="utf8")
    anchor = "function new_room_voice("
    program = replace(program, anchor, stamp + clock + "\n" + binding + "\n" + anchor)
    program = replace(program, "if play(row, false) then", "if play(row, true) then")
    program = replace(program, "            return playTimed(line)", """            if expression and idleFace then
                line.face, line.faceMotion, line.moveMouth = idleFace, row.faceMotion, row.moveMouth
            end
            return playTimed(line)""")
    program = replace(program, "action.voiceFailed = not audio:try_audio_play()", """action.voiceFailed = not audio:try_audio_play()
if action.line.face then
    action.line.face:begin({category=8}, false)
    action.line.face:expression(action.line)
end""")
    program = replace(program, 'if action then\nif action.voice == "starting"', '''if action then
if action.line.face then action.line.face:finish() end
if action.voice == "starting"''')
    program = replace(program, 'if not action then return false end\nif action.voice == "starting"', '''if not action then return false end
if action.releaseRemaining then
    action.releaseRemaining = action.releaseRemaining - dt
    if action.releaseRemaining <= 0 then
        setMotion(action.restore)
        action.releaseRemaining, action.motionComplete = nil, true
    end
end
if action.line.face and action.voice == "playing" then
    action.line.face:voice(action.line.moveMouth and audio:audio_playing())
end
if action.voice == "starting"''')
    program = replace(program, 'action.voice = "finished"\nhost:ui_visible("timer-voice-caption", false)',
                      '''action.voice = "finished"
if action.line.face then action.line.face:finish() end
host:ui_visible("timer-voice-caption", false)''')
    return replace(program, """if action.motionElapsed > action.motion.seconds then
setMotion(action.restore)
action.motionElapsed, action.motionComplete = nil, true""", """if action.motionElapsed > action.motion.seconds and
    (not action.motion.releaseSignal or action.voice == "finished") then
    action.motionElapsed = nil
    if action.motion.releaseSignal then
        setMotion(action.motion.releaseSignal)
        action.releaseRemaining = action.motion.releaseSeconds
    else
        setMotion(action.restore)
        action.motionComplete = true
    end""")


def settings(entry, markup):
    require(SWITCH not in entry["runtime"]["input"] and SWITCH not in markup, "Duplicate rest dialogue setting")
    entry = deepcopy(entry)
    entry["runtime"]["input"][SWITCH] = []
    marker = '<div id="settings-general">\n<span class="settings-heading" id="settings-general-heading"></span>'
    markup = replace(markup, marker, marker + """
<div class="settings-row"><button id="self-talk-filter" data-action="self-talk-filter"></button>
<span id="self-talk-status" role="status"></span></div>""")
    return entry, replace(markup, "</head>", """<style>
#display-panel #self-talk-filter {
    width: auto; min-width: 22vh; max-width: 49vh; height: auto; padding: .65vh 1.3vh;
    font-size: 2vh; line-height: 2.6vh; white-space: normal;
}
#display-panel #self-talk-status { max-width: 24vh; font-size: 1.7vh; color: #ffd395; }
</style>
</head>""")


def verify(inventory, files):
    require("phaseVoices" in inventory, "Rest dialogue requires the timed dialogue controller")
    return verify_pack(inventory, files, "restVoices", 61, VOICE_PIN)


def assemble(source, dev, sources, edits, mounted):
    from .room_graphics_live import ENTRY, UI
    paths = [local_input(dev, p) for p in ("source-lock/story-inventory.json",
                                           "audio-catalog/audio-catalog.json",
                                           "audio-playback/native-audio-report.json", "source-lock/animation-graph.json")]
    checked(paths[3], GRAPH_PIN)
    story, catalog, native = map(load, paths[:3])
    banks, clips, raw_motions = monologues(source, *paths)
    idle, _ = idle_responses(story, catalog["slots"], native["files"])
    config = timing(source)
    require(config == TIMING and len(clips) == sum(map(len, banks.values())) == 61, "Unexpected monologue rules")
    labels = {row["ID"]: row for row in story["localization"]}
    translated = {k: [labels[v][f] for f in FIELDS] for k, v in LABELS.items()}
    timer_key, response_key = table_file("timer"), table_file("responses")
    result = dict(edits)
    result[response_key] = deepcopy(edits[response_key])
    pools = result[response_key]["value"]
    require(set(pools) == {"idle", "work", "rest"} and list(map(voice_line, idle)) == pools["idle"],
            "Unexpected ordinary response set")
    pools["idle"] = list(map(make_row, idle))
    pools["selfTalk"] = dict(timing=config, labels=translated,
                             banks={key: list(map(make_row, rows)) for key, rows in banks.items()})
    result[timer_key] = deepcopy(edits[timer_key])
    motions = result[timer_key]["value"]["motions"]
    graph = edits[BODY] if BODY in edits else load(sources[BODY])
    name = HERO + "body-with-novel.gltf"
    model = edits[name] if name in edits else load(sources[name])
    require(not motions.keys() & {"3", "62", "68", "73"}, "Duplicate monologue motion")
    motions["3"] = hands(graph, model)
    for key in ("62", "68", "73"):
        clip = raw_motions[key]["clips"][0]
        motions[key] = native_motion(graph, model, "room-body-state-" + clip["state"], clip["guid"])
    for key in ("3", "62", "68", "73"):
        motions[key]["sourceCues"] = [True]
    timed = [r for pool in banks.values() for r in pool if "animationCue" in r]
    require(len(timed) == 9 and all(str(r["animationCue"]) in motions[str(r["bodyMotion"])]["cues"]
                                   for r in timed), "Missing monologue event")
    result[TIMER] = bind(edits[TIMER])
    result[ENTRY], result[UI] = settings(edits[ENTRY], edits[UI])
    recordings = {"assets/" + row["asset"]: row["sha256"] for row in clips}
    return attach_pack(dev, sources, result, mounted, recordings, 61, VOICE_PIN)
