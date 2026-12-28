"""Publish data-driven variants for animated equipment and static material skins."""
from __future__ import annotations

from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re
import uuid

from unity_material import sidecar, texture_source
from unity_rig_choices import add_choice_layer, mount_surface
from unity_source import local, write_json


def _asset(root, name):
    key = name.removeprefix("assets:/")
    path = (root / key).resolve()
    if not key or Path(key).name != key or path.parent != root.resolve():
        raise ValueError("Decoration asset must belong to the package")
    return path


def _read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def _one(rows, label):
    found = list(rows)
    if len(found) != 1:
        raise ValueError(f"Expected one {label}, got {len(found)}")
    return found[0]


def _skin_material(compiler, data):
    reference = data["Material"]
    key = "unity:material:" + reference["guid"] + ":" + local(reference)
    identity = str(uuid.uuid5(uuid.NAMESPACE_URL, key))
    assets = compiler.output
    template = _read(assets / ("material-" + identity + ".azurematerial"))
    texture = data["MainTex"]
    raw = texture_source(compiler.project, texture)
    digest = hashlib.sha256(raw).hexdigest()
    if raw.startswith(b"\x89PNG\r\n\x1a\n"):
        suffix = ".png"
    elif raw.startswith(b"\xff\xd8"):
        suffix = ".jpg"
    else:
        raise ValueError("Skin texture requires a PNG or JPEG")
    image = assets / ("image-" + digest[:20] + suffix)
    image_id = str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:image:" + digest))
    if not image.is_file():
        image.write_bytes(raw)
        sidecar(image, image_id)
    elif hashlib.sha256(image.read_bytes()).hexdigest() != digest:
        raise ValueError("Conflicting skin texture")
    material = template["surface"]["materials"][0]
    index = material["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    slot = str(template["surface"]["textures"][index]["source"])
    if template["textures"][slot]["asset"] == image_id:
        return identity
    template["textures"][slot]["asset"] = image_id
    skin = str(uuid.uuid5(uuid.NAMESPACE_URL, key + ":skin:" + digest))
    path = assets / ("material-" + skin + ".azurematerial")
    write_json(path, template)
    sidecar(path, skin)
    return skin


def _skin_options(compiler, rule, slot, binding):
    owner = local(compiler.transforms[slot["default"]].data["m_GameObject"])
    sources = compiler.components[owner].get("MonoBehaviour", ())
    table = _one((x.data["_skinDatas"]["m_list"] for x in sources if "_skinDatas" in x.data), "skin table")
    materials = []
    for key in rule["choices"]:
        data = _one((row["Value"] for row in table if str(row["Key"]) == key), "skin key " + key)
        mesh = data["Mesh"]
        if (compiler.project.relative(compiler.project.resolve(mesh)) != binding["source"]
                or local(mesh) != str(binding["fileID"]) or binding.get("meshNode") is not None):
            raise ValueError("Material variants require the same standalone mesh")
        materials.append(_skin_material(compiler, data))
    return {"node": binding["node"], "materials": materials, "initial": rule["choices"].index(rule["default"]) + 1}


def apply_skins(nodes, options):
    """Reuse geometry. Only one sibling instance of a skin is visible."""
    root = _one((n for n in nodes if n["id"] == options["node"]), "skin renderer")
    if set(root["materialSlots"]) != {"unity-slot-0"} or "azure.animator" in root["components"]:
        raise ValueError("A material skin requires one static material slot")
    ids = []
    for n, material in enumerate(options["materials"], 1):
        row = root
        if n > 1:
            node_id = root["id"] + "-skin-" + str(n)
            row = next((item for item in nodes if item["id"] == node_id), None)
            if row is None:
                row = deepcopy(root)
                row.update(id=node_id, unitySkinSource=root["id"])
                nodes.append(row)
            elif row.get("unitySkinSource") != root["id"]:
                raise ValueError("Skin node id already in use")
        row["materialSlots"]["unity-slot-0"] = material
        row["components"]["azure.renderable"]["data"]["visible"] = n == options["initial"]
        ids.append(row["id"])
    return ids


def _rig_options(assets, nodes, by_transform, variants, rule, slot, rigs):
    keys = rule["choices"]
    initial = keys.index(slot["default"]) + 1
    bound = [by_transform[key] for key in keys if key is not None]
    hosts = {row["node"] for row in bound if row.get("meshNode") is not None}
    host = _one(hosts, "shared decoration rig")
    anchor = next(x for x in bound if x["node"] == host)
    if host not in rigs:
        file = _asset(assets, anchor["mesh"])
        animator = nodes[host]["components"]["azure.animator"]["data"]
        graph = _asset(assets, animator["asset"].replace("assets:/choices-", "assets:/", 1))
        rigs[host] = {"model": _read(file), "graph": _read(graph),
                      "mesh": "choices-" + file.name, "motion": "choices-" + graph.name,
                      "slots": {}, "hidden": []}
    patch = rigs[host]
    model = patch["model"]
    parent = _one((n for n in model["nodes"] if anchor["meshNode"] in n.get("children", [])), "rig parent")
    if parent["name"] != nodes["node-" + slot["parent"]]["name"]:
        raise ValueError("Slot hierarchy does not match the rig")
    indices = []
    for key in keys:
        if key is None:
            indices.append(None)
            continue
        row = by_transform[key]
        joint = _one((i for i in parent["children"] if model["nodes"][i]["name"] == variants[key]), "joint")
        if row["node"] != host:
            item = _read(_asset(assets, row["mesh"]))
            patch["slots"].update(mount_surface(model, joint, item, nodes[row["node"]]["materialSlots"]))
            patch["hidden"].append(row["node"])
        elif row.get("meshNode") != joint:
            raise ValueError("Decoration renderer is bound to the wrong joint")
        indices.append(joint)
    add_choice_layer(model, patch["graph"], rule["parameter"], indices, initial)
    return {"node": host, "parameter": rule["parameter"], "initial": initial, "count": len(keys)}


def publish_outfits(compiler, slots, bindings, levels, mount):
    """Build from the preserved source rig on every refresh. Patch all lighting levels."""
    rules = compiler.runtime_config.get("decorationControls")
    if not rules or not mount or "table" not in mount:
        return {}
    assets = compiler.output
    nodes = {n["id"]: n for n in levels[0]["nodes"]}
    rows = {str(row["transform"]): row for row in bindings if row.get("transform") is not None}
    rigs, skins, groups = {}, {}, {}
    for rule in rules:
        name = rule["slot"]
        if not re.fullmatch("[a-zA-Z0-9_-]+", name) or name in groups:
            raise ValueError("Invalid or repeated slot " + name)
        slot = _one((s for s in slots if s["slot"] == name), "decoration slot " + name)
        keys = rule["choices"]
        if not 1 <= len(keys) <= 16 or len(set(keys)) != len(keys):
            raise ValueError("Expected unique decoration choices")
        if rule["kind"] == "rig":
            variants = {v["root"]: v["name"] for v in slot["variants"]}
            if any(k is not None and (k not in variants or k not in rows) for k in keys):
                raise ValueError("Unbound decoration renderer")
            groups[name] = _rig_options(assets, nodes, rows, variants, rule, slot, rigs)
        elif rule["kind"] == "skin":
            selected = _one((v for v in slot["variants"] if v["root"] == slot["default"]), "skin source")
            if rule["renderer"] not in [selected["root"], *selected["descendants"]]:
                raise ValueError("Skin renderer is outside selected slot")
            skin = skins[name] = _skin_options(compiler, rule, slot, rows[rule["renderer"]])
            groups[name] = {"initial": skin["initial"], "count": len(keys)}
        else:
            raise ValueError("Unknown decoration binding type")
    for patch in rigs.values():
        write_json(assets / patch["mesh"], patch.pop("model"))
        write_json(assets / patch["motion"], patch.pop("graph"))
    for level in levels:
        by_id = {n["id"]: n for n in level["nodes"]}
        for host, patch in rigs.items():
            target = by_id[host]
            resource = _one((r for r in level["resources"] if r["id"] == target["resourceId"]), "rig resource")
            resource["asset"] = "assets:/" + patch["mesh"]
            target["materialSlots"].update(patch["slots"])
            target["components"]["azure.animator"]["data"]["asset"] = "assets:/" + patch["motion"]
            for node in patch["hidden"]:
                by_id[node]["components"]["azure.renderable"]["data"]["visible"] = False
        for name, skin in skins.items():
            groups[name]["nodes"] = apply_skins(level["nodes"], skin)
    table = _asset(assets, mount["table"])
    view = _read(table)
    for menu in view["value"]["menus"]:
        for item in menu["items"]:
            if item["op"] == "equip":
                option = item["value"]
                group = groups.get(option["slot"])
                if not group or not 1 <= option["index"] <= group["count"]:
                    raise ValueError("Invalid decoration menu entry")
    view["value"]["outfits"] = groups
    write_json(table, view)
    return groups
