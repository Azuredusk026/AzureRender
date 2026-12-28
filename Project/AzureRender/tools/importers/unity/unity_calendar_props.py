"""Bind room-time decorations to an ordered calendar service and existing slot controls."""
from __future__ import annotations

import re

from unity_costume import _body, _one
from unity_launch import _code
from unity_source import local


def property_rule(source, wardrobe, event):
    code, swaps = map(_code, (source, wardrobe))
    activate, deactivate = _body(code, "Activate"), _body(code, "Deactivate")
    index, renderer, name = _one(re.findall(
        r'(\w+)=(\w+)\.sharedMesh\.GetBlendShapeIndex\("([^"]+)"\);', _body(code, "Setup")), "morph name")
    objects = re.findall(r"(\w+)\.gameObject\.SetActive\((?:value:)?true\);", activate)
    hidden = re.findall(r"(\w+)\.gameObject\.SetActive\((?:value:)?false\);", deactivate)
    morph = renderer+r"\.SetBlendShapeWeight\("+index+r",([0-9.]+)f?\);"
    values = [float(_one(re.findall(morph, body), "morph weight"))/100 for body in (deactivate, activate)]
    if (not objects or len(objects) != len(set(objects)) or sorted(hidden) != sorted(objects)
            or not all(0 <= v <= 1 for v in values) or values[0] == values[1]
            or _body(code, "OnStoryReady", r"ScenarioType\w+") != "Deactivate();"
            or _body(code, "OnStoryTidying") != "Activate();"):
        raise ValueError("Missing symmetric room event activation")
    method = _one(re.findall(r"\.(\w+)\(\);", activate), "temporary equipment method")
    step = _body(swaps, method)
    call = _one(re.findall(r"if\([\w.]+\.CurrentType\.Value==LimitedTimeEventType\."+re.escape(event)
                           +r"\)\{(\w+)\(\);\}", step), "temporary equipment switch")
    swap = _body(swaps, call)
    model = _one(re.findall(r"GetSkinsByModel\(\w+\.(\w+)\)", swap), "temporary equipment model")
    skin = _one(re.findall(r"ChangeDecoration\(\w+\.(\w+),(?:isSave:)?false\);", swap), "temporary equipment skin")
    return dict(objects=objects, renderer=renderer, morph=name, values=values, model=model, skin=skin)


def loop_rule(source, controller, chapter, field):
    setup, loop = map(_code, (source, controller))
    method = _one(re.findall(r'if\(![\w.]+\.PlayedScenarioGroupIDs\.Contains\("'+re.escape(chapter)
                             +r'"\)\)\{(\w+)\(\)\.Forget\(\);\}', setup), "unread start")
    value = r"(\d+(?:\.\d+)?)f?"
    delay = _one(re.findall(r"UniTaskVoid"+method+r"\(\)\{awaitUniTask.Delay\(TimeSpan.FromSeconds\("
                            +value+r"\)\);"+field+r"\.StartHeroineSunglassesShineLoop\(\);\}", setup), "start delay")
    times = _one(re.findall(r"while\((\w+)\)\{await\w+\.Shine\("+",".join([value]*3)+r",(\w+)\);"
                            r"if\(!\1\)\{break;\}awaitUniTask\.Delay\(TimeSpan\.FromSeconds\("+value
                            +r"\),ignoreTimeScale:false,PlayerLoopTiming\.Update,\5\);\}", loop), "shine loop")
    result = dict(zip(("delay", "rise", "hold", "fall", "interval"), map(float, [delay, *times[1:4], times[5]])))
    if (not all(0 <= x <= 600 for x in result.values()) or min(result["rise"], result["fall"]) <= 0
            or not re.search(r"\.OnStartWantTalk\.Subscribe\([^;]*\{StartHeroineSunglassesShineLoop\(\);", loop)
            or not re.search(r"\.OnEndWantTalk\.Subscribe\([^;]*\{StopHeroineSunglassesShineLoop\(isImmediate:false\);",
                             loop)):
        raise ValueError("Unsupported room prop loop")
    return result


def _season(assembly, rig, master, source, spec, parts):
    docs = assembly.compiler.docs
    renderer = docs[local(source[spec["renderer"]])]
    hair = assembly.rows[assembly.compiler.owners[local(renderer.data["m_GameObject"])]]
    if (renderer.kind != "SkinnedMeshRenderer" or hair["node"] != rig.patch["host"]
            or hair["morphs"].count(spec["morph"]) != 1):
        raise ValueError("Missing shared hair morph")
    shape = dict(node=hair["meshNode"], target=hair["morphs"].index(spec["morph"]), values=spec["values"])
    static, joints = [], []
    for field in spec["objects"]:
        obj = docs[local(source[field])]
        rows = list(parts(assembly, source[field]))
        if obj.kind != "GameObject" or int(obj.data["m_IsActive"]) or not rows:
            raise ValueError("Expected an inactive room event group")
        for row in rows:
            node, joint = row["node"], row.get("meshNode")
            if joint is None:
                if node in static or assembly.visible(row):
                    raise ValueError("Expected an independent inactive room prop")
                assembly.remember(node, False)
                static.append(node)
            else:
                if node != rig.patch["host"] or joint in joints or row["visible"]:
                    raise ValueError("Invalid seasonal equipment binding")
                joints.append(joint)
    model = _one((m for m in master["models"] if m["key"] == spec["model"]), "seasonal model")
    skin = _one((s for s in master["skins"] if s["key"] == spec["skin"]), "seasonal skin")
    if not joints or model["slot"] != skin["slot"] or skin["model"] == model["id"]:
        raise ValueError("Missing seasonal substitution")
    slot = max([*assembly.groups.keys(), *rig.axes.keys()])+1
    rig.axes[slot] = dict(slot=slot, initial=0, choices=[[], sorted(joints)], shape=shape)
    return dict(slot=slot, initial=0, static=sorted(static),
                swap=dict(slot=model["slot"], model=model["id"], skin=skin["key"]))


def room_props(assembly, rig, master, config, axes, parts):
    project, docs = assembly.compiler.project, assembly.compiler.docs

    def script(path):
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected a room prop controller")
        return project.read(path).decode("utf-8-sig")

    wardrobe = script((project.root / config["wardrobe"]).resolve(strict=True))
    reader = script((project.root / config["reader"]).resolve(strict=True))
    for rule in master["episodes"]["calendar"]["ordered"]:
        source = docs[rule["source"]].data
        code = script(project.resolve(source["m_Script"]))
        if not _body(_code(code), "Activate"):
            continue
        book = master["chapters"][rule["index"]-1]
        role = book["type"]
        if role in axes:
            from unity_story_props import event_rule
            axis = axes[role]
            kind, skin, commands = event_rule(code, wardrobe, reader)
            if kind != axis.get("scenario") or skin != axis["preview"]:
                raise ValueError("Mismatched room and story prop")
            loops = []
            for name, field in commands.items():
                control = docs[local(source[field])].data
                ref = script(project.resolve(control["m_Script"]))
                if ".OnStartWantTalk." in _code(ref):
                    loop = loop_rule(code, ref, book["id"], field)
                    loops.append(dict(loop, command=name, node=axis["targets"][name]["controller"]))
            axis["loop"] = _one(loops, "prompt animation")
        else:
            spec = property_rule(code, wardrobe, rule["key"])
            axis = axes[role] = _season(assembly, rig, master, source, spec, parts)
        axis["calendar"] = dict(key=rule["key"], chapter=book["id"])
