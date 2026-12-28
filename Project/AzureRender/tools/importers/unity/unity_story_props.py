"""Resolve scenario-scoped props and slot-local transient emission cues."""
from __future__ import annotations

import re
import uuid

from unity_costume import _body, _one
from unity_equipment_assets import material_key, read
from unity_launch import _code
from unity_source import _guid_header, local


def event_rule(event, wardrobe, reader):
    """Follow the event's activation, temporary substitution and reader dispatch."""
    code, swap, source = map(_code, (event, wardrobe, reader))
    ready = _body(code, "OnStoryReady", r"ScenarioType\w+")
    kind = _one(re.findall(r"!=ScenarioType\.(\w+)\)", ready), "event condition")
    activate = _body(code, "Activate")
    fields = re.findall(r"(\w+)\.Activate\(\);", activate)
    methods = re.findall(r"\.(\w+)\(\);", activate)
    method = _one((name for name in methods if "void"+name+"(){" in swap), "event substitution")
    skin = _one(re.findall(r"ChangeDecoration\(\w+\.(\w+),(?:isSave:)?false\);", _body(swap, method)), "preview")
    commands = {}
    for method, name in re.findall(r"UniTaskVoid(\w+)\([^)]*\)\{(\w+)\.Shine\(", code):
        sections = re.findall(r"caseCommandType\.(\w+):(.+?)(?=caseCommandType\.|$)", source)
        command = _one((k for k, body in sections if "."+method+"(" in body and "ReadNext();" in body), "cue")
        if command in commands:
            raise ValueError("Duplicate prop command")
        commands[command] = name
    if not fields or sorted(commands.values()) != sorted(fields):
        raise ValueError("Incomplete event prop bindings")
    return kind, skin, commands


def pulses(books, kind, commands):
    result = []
    for book in books:
        for row in book["rows"]:
            if row["op"] not in commands:
                continue
            times = list(map(float, row["args"]))
            if book["type"] != kind or len(times) != 4 or any(not 0 <= x <= 600 for x in times):
                raise ValueError("Invalid event prop cue")
            result.append(dict(command=row["op"], line=row["line"], delay=times[0],
                               rise=times[1], hold=times[2], fall=times[3]))
    if {cue["command"] for cue in result} != commands.keys():
        raise ValueError("Missing event prop command")
    return result


def emission_color(doc):
    surface = _one(doc["surface"]["materials"], "prop lens")
    extension = surface.get("extensions", {}).get("KHR_materials_emissive_strength", {})
    color = [x * extension.get("emissiveStrength", 1) for x in surface.get("emissiveFactor", [])]
    if len(color) != 3 or any(not 0 <= x <= 65504 for x in color):
        raise ValueError("Invalid prop emission colour")
    return color


def emission_controller(assembly, key, slot, identity):
    """Keep the renderer and its material unchanged. The equipment reset owns the controller."""
    kind = "azure.material-emission"
    name = "emission-" + uuid.uuid5(uuid.NAMESPACE_URL, "unity:emission:" + key + ":" + slot).hex
    for nodes in assembly.nodes:
        if nodes[key]["materialSlots"].get(slot) != identity:
            raise ValueError("Event material changed across levels")
        for node in nodes.values():
            control = node.get("components", {}).get(kind, {}).get("data", {})
            if name == node["id"] or ((control.get("targetNode") or node["id"]) == key and control.get("slot") == slot):
                raise ValueError("Duplicate emission control on " + key + " " + slot)
    for level, nodes in zip(assembly.levels, assembly.nodes, strict=True):
        nodes[name] = dict(id=name, unityEquipmentSource=key, components={
            "azure.transform": dict(type="azure.transform", version=1, data={}),
            kind: dict(type=kind, version=1, data=dict(slot=slot, gain=0, targetNode=key))})
        level["nodes"].append(nodes[name])
    return name


def _surface(assembly, rig, rows, material):
    identity = material_key(material)
    candidates = []
    for row in rows:
        node, index = row["node"], row.get("meshNode")
        slots = assembly.nodes[0][node]["materialSlots"]
        if index is not None:
            mesh = rig.model["meshes"][rig.model["nodes"][index]["mesh"]]
            names = {"unity-slot-" + str(x["material"]) for x in mesh["primitives"]}
        else:
            names = slots.keys()
        candidates.extend((node, key) for key in names if slots.get(key) == identity)
    key, slot = _one(candidates, "emissive renderer")
    assets = assembly.compiler.output
    source = assets / ("material-" + identity + ".azurematerial")
    color = emission_color(read(source))
    controller = emission_controller(assembly, key, slot, identity)
    return dict(node=key, slot=slot, source=identity, controller=controller, rgb=color)


def event_axis(assembly, rig, master, config, parts, ease):
    compiler = assembly.compiler
    project = compiler.project

    def script(path):
        if not path.is_relative_to(project.assets) or path.suffix != ".cs":
            raise ValueError("Expected an event script under Assets")
        return project.read(path).decode("utf-8-sig")

    paths = [(project.root / config[key]).resolve(strict=True) for key in ("source", "wardrobe", "reader")]
    kind, skin, commands = event_rule(*map(script, paths))
    _one((k for k in master["skins"] if k["key"] == skin), "event preview")
    guid = _guid_header(paths[0].with_suffix(".cs.meta"))
    source = _one((doc.data for doc in compiler.docs.values() if doc.kind == "MonoBehaviour"
                   and doc.data.get("m_Script", {}).get("guid") == guid), "event controller")
    if project.resolve(source["m_Script"]) != paths[0]:
        raise ValueError("Wrong event controller")
    static, joints, targets = [], [], {}
    for command, field in commands.items():
        obj = compiler.docs[local(source[field])].data
        if "_sunglasses" in obj:
            obj = compiler.docs[local(obj["_sunglasses"])].data
        code = _code(script(project.resolve(obj["m_Script"])))
        if ('_material.GetColor("_EmissionColor")' not in code or "_emissionColor.a=0f;" not in _body(code, "Setup")
                or "_object.SetActive(value:true);" not in _body(code, "Activate")):
            raise ValueError("Unsupported event prop setup")
        rows = list(parts(assembly, obj["_object"]))
        for row in rows:
            node, joint = row["node"], row.get("meshNode")
            if row["visible"]:
                raise ValueError("Expected inactive event prop")
            if joint is not None:
                if node != rig.patch["host"] or joint in joints:
                    raise ValueError("Invalid event prop binding")
                joints.append(joint)
            else:
                if node in static:
                    raise ValueError("Shared static event prop")
                assembly.remember(node, False)
                static.append(node)
        targets[command] = _surface(assembly, rig, rows, obj["_material"])
    if not joints:
        raise ValueError("Expected an attached event prop")
    slot = max([*assembly.groups.keys(), *rig.axes.keys()]) + 1
    rig.axes[slot] = dict(slot=slot, initial=0, choices=[[], sorted(joints)])
    return dict(scenario=kind, slot=slot, initial=0, static=sorted(static), preview=skin, targets=targets,
                ease=ease, pulses=pulses(master["chapters"], kind, commands))
