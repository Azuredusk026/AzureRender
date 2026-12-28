"""Compile serial chapter order, earned access and locked story outfit changes."""
from __future__ import annotations

from hashlib import sha256
import re

from unity_launch import _code


def _one(values, label):
    values = set(values)
    if len(values) != 1:
        raise ValueError("Expected one episode rule for " + label)
    return values.pop()


def _number(source, pattern):
    value = float(_one(re.findall(pattern, source), pattern))
    if not 0 < value <= 86400:
        raise ValueError("Out of range episode threshold")
    return value


def progression(sources, master):
    progress, timer, countup, defect, reader = (
        _code(sources[k]) for k in ("progress", "timer", "countup", "defect", "reader"))
    if ("FinishReadMainEpisodeNumber+1f" not in progress
            or "NextEpisodeNumber>FinishReadMainEpisodeNumber&&currentLevel>=NextEpisodeUnlockLevel" not in progress
            or "IsConnectionLost()" not in timer or "IsPossibleReconnect()&&!isTimerSkiped" not in timer
            or "LastStoryUnlockWorkSeconds+=" not in timer or "IsLatestMainEpisode(" not in reader):
        raise ValueError("Unsupported episode advancement rule")
    kind = _one(re.findall(r"\.Scenario==ScenarioType\.(\w+)&&\w+\.EpisodeNumber==nextEpisodeNumber", progress),
                "main scenario type")
    indices = sorted((x["episode"], i) for i, x in enumerate(master["chapters"], 1) if x["type"] == kind)
    if [k for k, _ in indices] != list(range(1, len(indices)+1)):
        raise ValueError("Expected a continuous episode sequence")
    books = [master["chapters"][i-1] for _, i in indices]
    target = int(_one(re.findall(r"NextEpisodeNumber==(\d+)f\)\{if\(CanShowConnectionLostNextEpisode\)", progress),
                      "reconnect chapter"))
    level = int(_one(re.findall(r"IsPossibleReconnect\(\)\{return[\w.]+CurrentLevel>=(\d+);", defect),
                     "reconnect level"))
    boundary = _one(re.findall(r"currentLevel>=(\d+)&&finishReadMainEpisodeNumber<(\d+)f", timer), "work threshold")
    if (not 1 <= target <= len(books) or books[target-1]["level"] != level
            or tuple(map(int, boundary)) != (level, target)):
        raise ValueError("Reconnect thresholds disagree")
    gate = dict(episode=target, level=level,
                accumulated=60*_number(timer, r"LastStoryUnlockWorkTime.TotalMinutes>=(\d+(?:\.\d+)?)"),
                countup=_number(countup, r"CompleteTimer\([\w.]+CurrentWorkSeconds<(\d+(?:\.\d+)?)\)"))
    lo, width, key = _one(re.findall(
        r"\(uint\)\(decorationType-(\d+)\)<=(\d+)u&&[\w.]+GetLockState\([\w.]+\.(\w+)\)\.IsLocked\.CurrentValue",
        reader), "locked outfit range")
    skins = [s for s in master["skins"] if int(lo) <= s["id"] <= int(lo)+int(width)]
    if (len(skins) != int(width)+1 or key not in {s["key"] for s in skins}
            or any(s["access"]["kind"] != "story" for s in skins)):
        raise ValueError("Incomplete episode outfit range")
    unlock = _one((s["access"]["chapter"] for s in skins), "outfit unlock")
    choices = {}
    for book in books:
        for row in book["rows"]:
            if row["op"] in ("Text", "VoiceText", "Selection", "Jump", "IfBetweenDateTime"):
                break
            if row["op"] == "ChangeLayout" and row["args"][0] in {s["key"] for s in skins}:
                choices[book["id"]] = row["args"][0]
    if not choices or unlock not in {b["id"] for b in books}:
        raise ValueError("Missing serialized outfit command or unlock")
    layout = dict(slot=_one((s["slot"] for s in skins), "outfit slot"), unlock=unlock, choices=choices)
    return dict(main=[i for _, i in indices], gate=gate, layout=layout)


def episode_plan(index, master):
    sources = {}
    project = index.project
    for name, ref in index.spec["episodes"].items():
        path = (project.root / ref).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected an episode source under Assets")
        raw = project.read(path)
        index.inputs[project.relative(path)] = sha256(raw).hexdigest()
        sources[name] = raw.decode("utf-8-sig")
    plan = progression(sources, master)
    if index.spec.get("calendarEvents"):
        from unity_calendar_events import calendar_plan
        plan["calendar"] = calendar_plan(index, master, plan)
    return plan
