"""Extract visit-time dialogue selection, short-talk clocks and per-break limits."""
from __future__ import annotations

from pathlib import Path
import re

from unity_launch import _code, _only
from unity_master import number
from unity_source import local


def limits(source):
    lo, hi = [float(source["_talkLotteryDelaySeconds" + name]) for name in ("Min", "Max")]
    if not 0 <= lo <= hi <= 86400:
        raise ValueError("Invalid talk timing")
    return {"lo": lo, "hi": hi, "reset": number(source["_resetDelaySeconds"], "reset", 0, 86400),
            "chance": number(source["_selfTalkProbability"], "probability", 0, 100),
            "limit": number(source["_oneBreakSelfTalkMax"], "limit", 0, 1000)}


def time_slots(clock):
    text = _code(clock)
    spans = re.findall(r"if\((\w+)\.Hour(>=?)(\d+)&&\1\.Hour(<=?)(\d+)\)"
                       r"\{returnTimeOfDayType\.(\w+);\}", text)
    default = _only(r"returnTimeOfDayType\.(\w+);(?=}|$)", text[text.rfind("returnTimeOfDayType."):])[1]
    if not spans or text.count("returnTimeOfDayType.") != len(spans) + 1:
        raise ValueError("Unsupported clock classification")
    hours = [None] * 24
    for _, start, low, end, high, name in spans:
        a, b = int(low) + (start == ">"), int(high) + (end == "<=")
        if not 0 <= a < b <= 24 or any(hours[a:b]):
            raise ValueError("Overlapping hour windows")
        hours[a:b] = [name] * (b - a)
    return [name or default for name in hours]


def welcome(selector, mapping, slots, chapters):
    text = _code(selector)
    periods = dict(re.findall(r"\.TimeOfDayType\.(\w+)=>ScenarioType\.(\w+)", _code(mapping)))
    intro = _only(r"\.IsNeedTutorial\)\{scenarioType=ScenarioType\.(\w+);", text)[1]
    anniversary = _only(r"\.TotalLoginCount%(\d+)==0\)\{scenarioType=ScenarioType\.(\w+);", text)
    chance = _only(r"\.IsOccurredInPercent\((\d+)[fF]?\)", text)[1]
    first = _only(r"GetTimeOfDayScenarioType\(\);\}else\{scenarioType=ScenarioType\.(\w+);\}"
                  r"\}else\{scenarioType=ScenarioType\.(\w+);\}", text)
    days = re.findall(r"elseif\(elapsedTotalDays<=(\d+)\)\{", text)
    types = re.findall(r"elseif\(elapsedTotalDays<=\d+\)\{scenarioType=ScenarioType\.(\w+);", text)
    final = re.findall(r"\}else\{scenarioType=ScenarioType\.(\w+);", text)
    if (len(types)+1 != len(days) or len(final) != 3 or len(slots) != 24 or set(slots) - periods.keys()
            or not re.search(r"\}else\{scenarioType=ScenarioType\.\w+;\}$", text)):
        raise ValueError("Unsupported return-visit selector")
    windows = []
    for d, name in zip(days, [first[1], *types]):
        minimum = windows[-1]["days"] + 1 if windows else 1
        windows.append({"days": number(d, "visit range", minimum, 36500), "type": name})
    hours = [periods[name] for name in slots]
    kinds = {intro, anniversary[2], first[1], first[2], *hours, *types, final[-1]}
    pools = _pools(kinds, chapters)
    return {"first": intro, "same": first[2], "milestone": number(anniversary[1], "milestone", 1),
            "reward": anniversary[2], "chance": number(chance, "likelihood", 0, 100),
            "windows": windows, "otherwise": final[-1], "hours": hours, "pools": pools}


def _pools(types, chapters):
    pools = {name: [] for name in sorted(types)}
    for i, book in enumerate(chapters, 1):
        if book["type"] in pools and any(r.get("text") for r in book["rows"]):
            pools[book["type"]].append(i)
    if not all(pools.values()):
        raise ValueError("Missing speech rows: " + str([k for k, v in pools.items() if not v]))
    return pools


def reactions(selector, names, slots, chapters):
    source = _code(selector)
    result, kinds = {}, set()
    for key, method in names.items():
        body = _only(r"\)" + re.escape(method) + r"\([^()]*\)\{(.+?)return\(scenarioType:"
                     r"ScenarioType\.(\w+),episodeNumber:\w+\);\}", source)
        chance = _only(r"\.IsOccurredInPercent\((\d+)[fF]?\)", body[1])[1]
        call = _only(r"return\(scenarioType:(\w+)\(\w+\),episodeNumber:\w+\);", body[1])[1]
        mapping = _only(r"ScenarioType" + re.escape(call) + r"\([^()]*\)\{(.+?)\};\}", source)[1]
        cases = re.findall(r"\.TimeOfDayType\.(\w+)=>ScenarioType\.(\w+)", mapping)
        rules = dict(cases)
        if set(slots) - rules.keys() or len(rules) != len(cases) or len(slots) != 24:
            raise ValueError("Missing or ambiguous speech period")
        hours = [rules[h] for h in slots]
        result[key] = {"default": body[2], "hours": hours, "chance": number(chance, "likelihood", 0, 100)}
        kinds.update([body[2], *hours])
    return result, _pools(kinds, chapters)


def special_pool(source, chapters, bounds=None):
    source = _code(source)
    role = _only(r"returnScenarioType\.(\w+);", source)[1]
    a, b = map(int, _only(r"_episodeList.Setup\((\d+),(\d+)\);", source).groups())
    chance = _only(r"\.IsOccurredInPercent\((\d+)[fF]?\)", source)[1]
    named = _pools({role}, chapters)[role]
    pairs = [(chapters[i-1]["episode"], i) for i in named if a <= chapters[i-1]["episode"] <= b]
    if not pairs or b-a+1 != len(pairs) or len(dict(pairs)) != len(pairs):
        raise ValueError("Unbound speech episodes: " + role)
    rule = {"pool": [i for _, i in sorted(pairs)], "chance": number(chance, "speech chance", 0, 100)}
    if bounds:
        if "_playedDate==DateTime.Now.Date" not in source:
            raise ValueError("Unsupported worked-time selector")
        return dict(rule, **bounds)
    hours = _only(r"if\([\w.]+\.Hour!=(\d+)(?:\|\|\w+\.Minute>(\d+))?\)", source)
    return dict(rule, hour=number(hours[1], "hour", 0, 23), untilMinute=number(hours[2] or 59, "minute", 0, 59))


def _children(text):
    instances = dict(re.findall(r"(_\w+)=new(\w+)\(\);", text))
    keys = re.findall(r"(_\w+)\.IsNeedPlayVoice\(\)", text)
    if not keys or len(set(keys)) != len(keys) or set(keys) - instances.keys():
        raise ValueError("Unsupported speech selectors")
    return [(k, instances[k]) for k in keys]


def schedules(spec, read, chapters):
    rules = []
    for kind in ("current", "worked"):
        text = _code(read(spec[kind]))
        for key, child in _children(text):
            bounds = {}
            if kind == "worked":
                gate = _only(r"_totalWorkedSeconds>=(\w+)&&_totalWorkedSeconds<(\w+)&&"
                             + re.escape(key) + r"\.IsNeedPlayVoice", text)
                for label, variable in zip(("min", "max"), gate.groups()):
                    value = _only(re.escape(variable) + r"=(\d+)[fF]?;", text)[1]
                    bounds[label] = number(value, "worked seconds", 0, 365 * 86400)
                if bounds["max"] <= bounds["min"]:
                    raise ValueError("Invalid work interval")
            rules.append(special_pool(read(child), chapters, bounds))
    return rules


def departure(text, read, master):
    rules = []
    for _, child in _children(_code(text)):
        body = _code(read(child))
        if ".TotalHours" not in body:
            continue
        role = _only(r"returnScenarioType\.(\w+);", body)[1]
        table = _only(r"\.GameEndTalkData\.(\w+);", body)[1]
        bound = _only(r"\.TotalHours([<>])\(double\)_talkData\.(\w+)\)", body)
        def field(name):
            return name[0].lower() + name[1:]
        row = master["farewell"][field(table)]
        value = number(row[field(bound[2])], "visit hours", 0, 365*24) * 3600
        rules.append({"type": role, "chance": number(row["selectionProbability"], "chance", 0, 100),
                      "min" if bound[1] == "<" else "max": value})
    if not rules:
        raise ValueError("Missing departure conditions")
    return rules


def bind_conversation(compiler, spec, controller, master):
    def source(name):
        path = (compiler.project.root / name).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(compiler.project.assets):
            raise ValueError("Invalid selector source")
        return _code(compiler.project.read(path).decode("utf-8-sig"))

    def related(name):
        if not re.fullmatch(r"\w+", name):
            raise ValueError("Invalid selector name")
        return source(Path(spec["clock"]).with_name(name + ".cs"))

    chapters = master["chapters"]
    speech = compiler.docs[local(controller[spec["controller"]])].data
    text = source(spec["source"])
    selector = _only(r"stringReadyHeroineSpeak\([^()]*\)\{(.+?)intepisodeNumber=", text)[1]
    mapping = _only(r"ScenarioTypeGetTimeOfDayScenarioType\(\)\{(.+?)\};\}", text)[1]
    slots = time_slots(source(spec["clock"]))
    programs, pools = reactions(source(spec["reactionSource"]), spec["reactions"], slots, chapters)
    exits = departure(related(spec["exit"]), related, master)
    pools.update(_pools({row["type"] for row in exits}, chapters))
    return {"idle": limits(speech), "interval": master["talkInterval"], "reactions": programs,
            "welcome": welcome(selector, mapping, slots, chapters), "pools": pools, "exit": exits,
            "specials": schedules(spec, related, chapters), "choice": master["choiceTalk"]}
