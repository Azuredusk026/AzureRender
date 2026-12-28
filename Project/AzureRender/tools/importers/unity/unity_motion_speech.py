"""Derive voice choices from an attached motion behaviour and its clip event methods."""
from __future__ import annotations

import re

from unity_actor import _one
from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members
from unity_source import GUID


def _gate(code):
    seconds = _one(re.findall(
        r"boolIsCanPlayMotionVoice\(\)\{if\(![\w.]+\.IsPlaySelfTalk\.Value\)\{returnfalse;\}"
        r"if\(\(DateTime\.Now-\w+\.LastVoiceDateTime\)\.TotalSeconds<(\d+(?:\.\d+)?)[fd]?\)"
        r"\{returnfalse;\}returntrue;\}", code), "motion voice cooldown")
    if not 0 <= float(seconds) <= 3600:
        raise ValueError("Invalid motion voice cooldown")
    return float(seconds)


def _episodes(body, kind, mode, fields, plan):
    if re.fullmatch(r"int\w+=\d+;", body):
        return [int(body.split("=")[1][:-1])]
    assignment = re.fullmatch(r"int(\w+)=0;(.+)", body)
    if not assignment:
        raise ValueError("Unexpected motion voice assignment")
    variable, tail = assignment.groups()
    single = re.fullmatch(variable+r"=(\d+);", tail)
    if single:
        return [int(single[1])]
    condition = re.fullmatch(kind+r"(\w+)=_voicePlayKind;if\(\(uint\)\(\1-(\d+)\)<=(\d+)u\)\{"
                             +variable+r"=(\d+);\}", tail)
    if condition and 0 <= mode-int(condition[2]) <= int(condition[3]):
        return [int(condition[4])]
    switch = re.fullmatch(r"switch\(_voicePlayKind\)\{case"+kind+r"\.Random:(.*?)break;(.*)\}", tail)
    if not switch:
        raise ValueError("Unrecognized motion voice play mode")
    choice = switch[1]
    gate = re.fullmatch(r"if\(UnityEngine\.Random\.Range\(1,101\)<=(\w+)\)\{(.*)\}", choice)
    if gate:
        value = fields.get(gate[1])
        if not re.fullmatch(r"\d{1,3}", str(value)) or int(value) > 100:
            raise ValueError("Invalid motion voice probability " + gate[1])
        choice, plan["chance"] = gate[2], int(value)
    bounds = re.fullmatch(variable+r"=UnityEngine\.Random\.Range\((\d+),(\d+)\);", choice)
    if not bounds or not 0 < int(bounds[1]) < int(bounds[2]) <= int(bounds[1])+128:
        raise ValueError("Invalid motion voice range")
    numbers = list(range(int(bounds[1]), int(bounds[2])))
    other = r"case"+kind+r"\.\w+:"+variable+r"=(\d+);break;"
    if (re.sub(other, "", switch[2]) or sorted(map(int, re.findall(other, switch[2]))) != numbers):
        raise ValueError("Inconsistent motion voice alternatives")
    return numbers


def motion_speech(source, fields, events, master):
    code = _code(source)
    kind = _one(re.findall(r"private(\w+)_voicePlayKind=\1\.Random;", code), "default voice mode")
    default = _one((n for n, key in enum_members(source, kind).items() if key == "Random"), "voice mode")
    guard = _gate(code)
    rules = {}
    for name in sorted(events):
        if "void"+name+"()" not in code:
            continue
        body = _body(code, name)
        if ".WantPlayVoiceTextScenario(" not in body:
            continue
        rule = {}
        guarded = re.fullmatch(r"if\(IsCanPlayMotionVoice\(\)\)\{(.*)\}", body)
        early = "if(!IsCanPlayMotionVoice()){return;}"
        if guarded or body.startswith(early):
            rule["cooldown"] = guard
            body = guarded[1] if guarded else body[len(early):]
        args = re.fullmatch(r"(.+?)(?:if\((\w+)!=0\)\{)?\w+\.WantPlayVoiceTextScenario\(ScenarioType\.(\w+),"
                            r"(\w+)\);_onPlayMotionVoice\.OnNext\(Unit\.Default\);\}?", body)
        if (not args or args[2] not in (None, args[4]) or not args[1].startswith("int"+args[4]+"=")
                or bool(args[2]) != body.endswith("}")):
            raise ValueError("Unrecognized voice request " + name)
        numbers = _episodes(args[1], kind, default, fields, rule)
        choices = []
        for number in numbers:
            index, book = _one(((i, row) for i, row in enumerate(master["chapters"], 1)
                                if row["type"] == args[3] and row["episode"] == number), "voice chapter")
            line = _one(book["rows"], "short voice line")
            if line["op"] != "VoiceText" or not master["voices"].get(line.get("text")):
                raise ValueError("Missing motion voice asset")
            choices.append(index)
        rules[name] = dict(rule, choices=choices)
    if not rules:
        raise ValueError("No matching motion voice clip events")
    return rules


def bind_motion_speech(compiler, path, events, master, actions):
    project = compiler.project
    script = (project.root / path).resolve(strict=True)
    if script.suffix != ".cs" or not script.is_relative_to(project.assets):
        raise ValueError("Expected motion behaviour in Unity Assets")
    meta = project.read(script.with_suffix(".cs.meta")).decode("utf-8-sig")
    guid = _one(GUID.finditer(meta), "motion behaviour GUID")[1].lower()
    source = _one((item.data for item in compiler.docs.values() if item.kind == "MonoBehaviour"
                   and item.data.get("m_Script", {}).get("guid", "").lower() == guid
                   and int(item.data.get("m_Enabled", 0))), "attached motion behaviour")
    if project.resolve(source["m_Script"]) != script:
        raise ValueError("Unexpected motion behaviour script")
    code = project.read(script).decode("utf-8-sig")
    for name, plan in motion_speech(code, source, events, master).items():
        actions.setdefault(name, {})["voice"] = plan
