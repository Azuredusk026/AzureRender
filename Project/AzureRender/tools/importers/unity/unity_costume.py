"""Compile a binary story prop, its paired morph and temporary equipment substitution."""
from __future__ import annotations

import re

from unity_launch import _code
from unity_master import enum_members
from unity_source import local

_ID = r"[a-zA-Z_]\w*"


def _one(items, label):
    result = list(items)
    if len(result) != 1:
        raise ValueError("Missing or ambiguous costume " + label)
    return result[0]


def _body(code, method, parameters=""):
    start = _one(re.finditer(r"void" + re.escape(method) + r"\(" + parameters + r"\)\{", code), method)
    depth = 1
    for token in re.finditer(r'[{}]|"[^"]*"', code[start.end():]):
        if token[0] == "{":
            depth += 1
        elif token[0] == "}":
            depth -= 1
            if not depth:
                return code[start.end():start.end()+token.start()]
    raise ValueError("Truncated costume method")


def switches(source, wardrobe, kind, command):
    enum = set(enum_members(source, kind).values())
    code = _code(source)
    switch = _body(code, command, re.escape(kind) + _ID)
    arms = re.findall(r"case" + re.escape(kind) + r"\.(" + _ID + r"):(" + _ID + r")\(\);break;", switch)
    if len(arms) != 2 or {x for x, _ in arms} != enum:
        raise ValueError("Expected a binary costume selector")
    cases = {}
    for name, method in arms:
        body = _body(code, method)
        obj, enabled = _one(re.findall(r"(" + _ID + r")\.SetActive\((?:value:)?(true|false)\);", body), "root")
        mesh, index, weight = _one(re.findall(
            r"(" + _ID + r")\.SetBlendShapeWeight\((\d+),(\d+(?:\.\d+)?)f?\);", body), "shape")
        cases[enabled] = ((obj, mesh, int(index)), name, float(weight)/100., body)
    if (len(cases) != 2 or cases["false"][0] != cases["true"][0]
            or any(not 0 <= row[2] <= 1 for row in cases.values())):
        raise ValueError("Inconsistent costume pair")
    obj, mesh, target = cases["true"][0]
    spec = dict(active=cases["true"][1], inactive=cases["false"][1], object=obj, renderer=mesh,
                target=target, values=[cases[k][2] for k in ("false", "true")])
    if wardrobe:
        swap = _code(wardrobe)
        calls = re.findall(r"\.(" + _ID + r")\(\);", cases["true"][3])
        body = _one((_body(swap, f) for f in calls if "void" + f + "(){" in swap), "substitution")
        model = _one(re.findall(r"GetSkinsByModel\(\w+\.(" + _ID + r")\)", body), "model")
        skin = _one(re.findall(r"ChangeDecoration\(\w+\.(" + _ID + r"),(?:isSave:)?false\);", body), "skin")
        spec["swap"] = dict(model=model, skin=skin)
    return spec


def costume_axis(assembly, rig, master, config, parts):
    project = assembly.compiler.project

    def source(key):
        path = (project.root / config[key]).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected a local costume script")
        return project.read(path).decode("utf-8-sig")

    command = config["command"]
    spec = switches(source("source"), source("wardrobe") if config.get("wardrobe") else "",
                    config["enum"], command)
    keys = {r["args"][0] for b in master["chapters"] for r in b["rows"] if r["op"] == command}
    if not keys or keys - {spec["active"], spec["inactive"]}:
        raise ValueError("Unknown or missing costume command binding")
    root, mesh = spec.pop("object"), spec.pop("renderer")
    obj = _one((doc.data for doc in assembly.compiler.docs.values() if doc.kind == "MonoBehaviour"
                and mesh in doc.data and root in doc.data), "controller")
    if project.resolve(obj["m_Script"]) != (project.root / config["source"]).resolve():
        raise ValueError("Unexpected costume behaviour")
    renderer = assembly.compiler.docs[local(obj[mesh])]
    if renderer.kind != "SkinnedMeshRenderer":
        raise ValueError("Expected a costume morph renderer")
    target = assembly.compiler.owners[local(renderer.data["m_GameObject"])]
    hair = assembly.rows[target]
    draws = list(parts(assembly, obj[root]))
    if (not draws or any(x.get("node") != rig.patch["host"] or x.get("meshNode") is None
                         for x in [hair, *draws]) or any(x["visible"] for x in draws)):
        raise ValueError("Expected hidden costume parts on the same rig")
    shape = dict(node=hair["meshNode"], target=spec.pop("target"), values=spec.pop("values"))
    if shape["target"] >= len(hair["morphs"]):
        raise ValueError("Missing costume shape")
    if "swap" in spec:
        swap = spec["swap"]
        model = _one((x for x in master["models"] if x["key"] == swap["model"]), "replacement model")
        skin = _one((x for x in master["skins"] if x["key"] == swap["skin"]), "replacement skin")
        if model["slot"] != skin["slot"] or skin["model"] == model["id"]:
            raise ValueError("Invalid costume substitution")
        swap.update(model=model["id"], slot=model["slot"])
    slot = max([*assembly.groups.keys(), *rig.axes.keys()]) + 1
    rig.axes[slot] = dict(slot=slot, initial=0, choices=[[], [row["meshNode"] for row in draws]], shape=shape)
    return dict(spec, slot=slot, initial=0)
