"""Link short dialogue to its Animator parameter, timed transitions and typed event marker."""
from collections import defaultdict
from math import isfinite
import re

from unity_actor import _one
from unity_launch import _code


def timing_plan(ai, reader):
    code, story = _code(ai), _code(reader)
    skip = _one(re.findall(r"if\(targetNovel\.BodyMotion==(-?\d+)\)\{\w+=true;_isCanPlayPomodoroVoice=true;"
                           r"\}else\{_pomodoroVoicePlayType=int\.Parse\(targetNovel\.Arg1\);"
                           r"_isCanPlayPomodoroVoice=_pomodoroVoicePlayType==0;\}", code), "instant voice")
    event = _one(re.findall(r"void(\w+)\(int(\w+)\)\{if\(_pomodoroVoicePlayType==\2\)"
                            r"\{_isCanPlayPomodoroVoice=true;\}\}", code), "voice timing event")[0]
    command, after, reset, timeout = _one(re.findall(
        r"caseCommandType\.(PomodoroVoiceText):\{NovelDatanovelData=_currentNovel;"
        r"if\(novelData\.Arg2==(-?\d+)f\)\{awaitCommandPomodoroVoiceText\(novelData\);"
        r"_heroineService\.OnPlayPomodoroVoice\(\);_heroineService\.LookInitSlowly\(\);"
        r"_heroineService\.InitHeroineFacialAfterDelay\(([\d.]+)f\);CommandPomodoroVoiceChangeMotion\(novelData\);\}"
        r"else\{_heroineService\.SettingAdjustTimingVoiceType\(int\.Parse\(novelData\.Arg1\)\);"
        r"CommandPomodoroVoiceChangeMotion\(novelData\);isCanceled=awaitWaitWithTimeout\(\(\)=>"
        r"_heroineService\.IsCanPlayPomodoroVoice\(\),([\d.]+)f,_endStoryCts\.Token\);"
        r"if\(isCanceled\)\{_heroineService\.OnEndPomodoroVoice\(\);break;\}"
        r"awaitCommandPomodoroVoiceText\(novelData\);_heroineService\.OnPlayPomodoroVoice\(\);\}"
        r"_heroineService\.OnEndPomodoroVoice\(\);break;\}", story), "voice timing command")
    if not 0 <= float(reset) < float(timeout) <= 600:
        raise ValueError("Invalid voice delay or timeout")
    return dict(event=event, command=command, skip=int(skip), after=int(after), timeout=float(timeout), reset=float(reset))


def _track(graph, parameter, motion, markers, event, duration):
    # Entry states do not necessarily share their names with the enum member.
    condition = dict(parameter=parameter, op="==", value=motion)
    first = _one({t["to"] for t in graph["transitions"] if condition in t.get("conditions", [])},
                 "speech transition for " + str(motion))
    result = dict(value=motion, state=first, markers={})
    target, start, age = first, 0., 0.
    visited = set()
    while not target.startswith("@"):
        if target in visited:
            raise ValueError("Cycle in speech animation")
        visited.add(target)
        state = _one((s for s in graph["states"] if s["name"] == target), "speech state")
        clip = state["clip"]
        edges = [row for row in graph["timeline"] if row["from"] == target]
        if len(edges) > 1:
            raise ValueError("Ambiguous speech timeline")
        if not edges and state.get("loop") and target != first:
            break
        stop = edges[0]["afterSeconds"] if edges else duration(clip)
        if not 0 <= start < stop or not isfinite(stop):
            raise ValueError("Invalid speech motion timing")
        for track in graph["eventTracks"]:
            if track["clip"] != clip:
                continue
            for item in track["events"]:
                if (item["name"] != event or item["intParameter"] not in markers
                        or not start <= item["seconds"] <= stop):
                    continue
                key = str(item["intParameter"])
                if key in result["markers"]:
                    raise ValueError("Ambiguous speech marker for " + first)
                result["markers"][key] = dict(state=target, clip=clip, ordinal=item["ordinal"], seconds=item["seconds"])
        age += stop-start
        if not edges:
            break
        target, start = edges[0]["to"], edges[0].get("startSeconds", 0.)
    if result["markers"].keys() != {str(k) for k in markers}:
        raise ValueError("Missing speech marker for " + first)
    result["duration"] = age
    return result


def motion_cues(graph, parameter, rows, plan, duration):
    required = defaultdict(set)
    for row in rows:
        body = row["body"]
        if body == plan["skip"]:
            continue
        marker, order = map(int, row["args"][:2])
        if marker < 0:
            raise ValueError("Invalid speech marker")
        numbers = required[body]
        if order != plan["after"] and marker:
            numbers.add(marker)
    return {str(k): _track(graph, parameter, k, markers, plan["event"], duration) for k, markers in required.items()}


def bind_timing(compiler, ai, source, table, master, parameter, service):
    project = compiler.project
    reader = (project.root / source).resolve(strict=True)
    if reader.suffix != ".cs" or not reader.is_relative_to(project.assets):
        raise ValueError("Expected a dialogue reader in Unity Assets")
    script = project.resolve(ai["m_Script"])
    plan = timing_plan(project.read(script).decode("utf-8-sig"), project.read(reader).decode("utf-8-sig"))
    gaze = _code(project.read((project.root / service).resolve(strict=True)).decode("utf-8-sig"))
    delay = _one(re.findall(r"voidLookInitSlowly\(\)\{\w+\.PlayFromLook\(([\d.]+)f,Ease\.OutQuad\)"
                            r"\.Forget\(\);\}", gaze), "look return")
    if not 0 < float(delay) < plan["timeout"]:
        raise ValueError("Invalid look return")
    plan["gaze"] = dict(duration=float(delay), ease=6)
    rows = [r for b in master["chapters"] for r in b["rows"] if r["op"] == plan["command"]]
    if not rows or any(not master["voices"].get(row.get("text")) for row in rows):
        raise ValueError("Incomplete timed voice table")

    def duration(clip):
        samplers = table.model["animations"][clip]["samplers"]
        return max(table.model["accessors"][s["input"]]["max"][0] for s in samplers)

    plan["tracks"] = motion_cues(table.graph, parameter, rows, plan, duration)
    if not plan["tracks"] or max(track["duration"] for track in plan["tracks"].values()) > plan["timeout"]:
        raise ValueError("Invalid timed voice motion range")
    return plan
