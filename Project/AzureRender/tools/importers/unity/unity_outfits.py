"""Publish data-driven variants for animated equipment and static material skins."""
from __future__ import annotations

from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re
import uuid

from unity_material import ensure_material, sidecar, texture_source
from unity_activity import attach_prop, initial_clip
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
    template = _read(ensure_material(compiler, reference, identity))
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


def published_rigs(levels):
    """Return the previous rig products only when mesh and Animator agree."""
    result = set()
    for level in levels:
        rigs = set()
        for node in level.get("nodes", ()):
            animator = node.get("components", {}).get("azure.animator", {}).get("data", {})
            if node.get("resourceId") and str(animator.get("asset")).startswith("assets:/choices-"):
                rigs.add(node["resourceId"])
        for row in level.get("resources", ()):
            if row.get("id") in rigs and str(row.get("asset")).startswith("assets:/choices-"):
                result.add(row["asset"].removeprefix("assets:/"))
    return result


def _rig(assets, nodes, anchor, rigs):
    host = anchor["node"]
    if host not in rigs:
        file = _asset(assets, anchor["mesh"])
        animator = nodes[host]["components"]["azure.animator"]["data"]
        graph = _asset(assets, animator["asset"].replace("assets:/choices-", "assets:/", 1))
        rigs[host] = {"model": _read(file), "graph": _read(graph),
                      "mesh": "choices-" + file.name, "motion": "choices-" + graph.name,
                      "slots": {}, "hidden": []}
    return rigs[host]


def include_inactive_rigs(assets, levels, bindings, rigs):
    """Refresh old platform-specific derivatives that are no longer selected by equipment."""
    level = levels[0]
    nodes = {n["id"]: n for n in level["nodes"]}
    resources = {r["id"]: r.get("asset") for r in level.get("resources", ())}
    for row in bindings:
        host = row["node"]
        if host in rigs or host not in nodes:
            continue
        node = nodes[host]
        motion = node.get("components", {}).get("azure.animator", {}).get("data", {}).get("asset", "")
        if (not motion.startswith("assets:/choices-")
                or resources.get(node.get("resourceId")) != "assets:/choices-" + row["mesh"].removeprefix("assets:/")):
            continue
        # Keep stable resource IDs and ownership. Discard the previous choices, including
        # their material slots and animation layers, by rebuilding from the unmodified rig.
        patch = _rig(assets, nodes, row, rigs)
        patch["state"] = patch["graph"]["initial"]


def _rig_options(assets, nodes, by_transform, variants, rule, slot, rigs):
    keys = rule["choices"]
    initial = keys.index(slot["default"]) + 1
    bound = [by_transform[key] for key in keys if key is not None]
    hosts = {row["node"] for row in bound if row.get("meshNode") is not None}
    host = _one(hosts, "shared decoration rig")
    anchor = next(x for x in bound if x["node"] == host)
    patch = _rig(assets, nodes, anchor, rigs)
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


def _activity_visibility(rule, rows):
    """Only bound surfaces may be explicitly shown within a host rig."""
    values = {}
    for field, visible in (("hide", False), ("show", True)):
        keys = rule.get(field, [])
        if not isinstance(keys, list):
            raise ValueError("Expected a list of activity renderers")
        for key in keys:
            if not isinstance(key, str) or key not in rows or key in values:
                raise ValueError("Unknown or repeated activity renderer")
            if visible and rows[key].get("meshNode") is None:
                raise ValueError("Only bound rig surfaces can be shown")
            values[key] = visible
    return values


def _activity(assets, nodes, rows, rule, rigs):
    anchor = rows[rule["anchor"]]
    if anchor.get("meshNode") is None:
        raise ValueError("Expected a bound activity rig")
    patch = _rig(assets, nodes, anchor, rigs)
    if "state" in patch:
        raise ValueError("Only one initial state is allowed for an activity rig")
    patch["host"] = anchor["node"]
    patch["state"] = rule["state"]
    clip = initial_clip(patch["model"], patch["graph"], rule["state"], rule.get("parameters"))
    for key, visible in _activity_visibility(rule, rows).items():
        row = rows[key]
        if row.get("meshNode") is None:
            parent = nodes[row["node"]].get("parentId")
            root = nodes[anchor["node"]].get("parentId")
            visited = set()
            while parent and parent not in visited and parent != root:
                visited.add(parent)
                parent = nodes[parent].get("parentId")
            if not root or parent != root or row["node"] == anchor["node"]:
                raise ValueError("Hidden prop must belong to the activity rig")
            patch["hidden"].append(row["node"])
            continue
        index = row["meshNode"]
        model_nodes = patch["model"]["nodes"]
        if (row["node"] != anchor["node"] or type(index) is not int
                or not 0 <= index < len(model_nodes) or "mesh" not in model_nodes[index]):
            raise ValueError("Expected a bound renderer within the activity rig")
        node = model_nodes[index]
        node.setdefault("extensions", {})["AZURE_node_opacity"] = {"schemaVersion": 1, "opacity": int(visible)}
        used = patch["model"].setdefault("extensionsUsed", [])
        if "AZURE_node_opacity" not in used:
            used.append("AZURE_node_opacity")
    for part in rule.get("props", []):
        row = rows[part["renderer"]]
        if row.get("meshNode") is not None or row["node"] in patch["hidden"]:
            raise ValueError("Expected an independent activity prop")
        owner = nodes[row["node"]]
        root = nodes[owner["parentId"]]
        joint = nodes[root["parentId"]]
        item = _read(_asset(assets, row["mesh"]))
        events, binding = [], {}
        if "events" in part:
            from unity_actor import prop_events
            graph = _read(_asset(assets, owner["components"]["azure.animator"]["data"]["asset"]))
            events = prop_events(patch, part["events"], item, graph)
        slots = attach_prop(assets, patch["model"], [joint["name"], root["name"]], item,
                            owner["materialSlots"], clip, part["clip"], events=events, binding=binding)
        patch.setdefault("attachments", {})[part["renderer"]] = binding["joint"]
        patch["slots"].update(slots)
        patch["hidden"].append(row["node"])


def prop_defaults(levels, view):
    """Restore explicitly chosen optional scenery before the first UI update."""
    targets = {}
    for menu in view["menus"]:
        for item in menu["items"]:
            if item["op"] != "prop":
                continue
            spec = item["value"]
            key = spec["node"]
            if not isinstance(key, str) or key in targets or type(spec.get("visible")) is not bool:
                raise ValueError("Invalid or ambiguous scenery toggle")
            targets[key] = spec["visible"]
    for level in levels:
        for key, visible in targets.items():
            node = _one((n for n in level["nodes"] if n["id"] == key), "scenery renderer")
            if "azure.renderable" not in node["components"]:
                raise ValueError("Scenery toggle requires a renderable")
            node["components"]["azure.renderable"]["data"]["visible"] = visible


def publish_outfits(compiler, slots, bindings, levels, mount):
    """Build from the preserved source rig on every refresh. Patch all lighting levels."""
    rules = compiler.runtime_config.get("decorationControls", [])
    activities = compiler.runtime_config.get("rigPresentation", [])
    if not mount or "table" not in mount:
        return {}
    table = _asset(compiler.output, mount["table"])
    view = _read(table)
    equipment = "skins" in view["value"].get("inventory", {})
    if equipment:
        from unity_equipment import Assembly, reset_levels
        if rules:
            raise ValueError("Select one source of equipment bindings")
        reset_levels(levels)
    prop_defaults(levels, view["value"])
    if not (rules or activities or equipment):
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
    for activity in activities:
        if "actorInput" in view["value"]:
            from unity_actor import actor_initial
            actor = compiler.runtime_config["uiPresentation"]["director"]
            patch = _rig(assets, nodes, rows[activity["anchor"]], rigs)
            activity = actor_initial(compiler, patch, actor, activity)
        _activity(assets, nodes, rows, activity, rigs)
    if equipment:
        library = _read(_asset(assets, mount["librarySet"]))
        source = _one((t["asset"] for t in library["tables"] if t["name"] == "master"), "equipment catalog")
        master = _read(_asset(assets, source))["value"]
        options = compiler.runtime_config["uiPresentation"]["inventory"]
        assembly = Assembly(compiler, master, rows, levels, lambda row: _rig(assets, nodes, row, rigs), options)
        props = {}
        if "actorInput" in view["value"]:
            from unity_actor import action_styles, compile_actor
            actor = compiler.runtime_config["uiPresentation"]["director"]
            tap = view["value"].pop("actorInput")
            activity = _one(activities, "actor rig")
            spec, props = compile_actor(assembly, activity, master, actor, tap["trigger"], tap["aspect"])
            view["value"]["actor"] = spec
            with _asset(assets, mount["rcss"]).open("a", encoding="utf-8") as sheet:
                sheet.write(action_styles(spec["trigger"], spec["areas"]))
        view["value"]["equipment"] = dict(assembly.build(), props=props)
        include_inactive_rigs(assets, levels, bindings, rigs)
    for patch in rigs.values():
        patch["slotNames"] = {str(m["extras"]["azureSlotId"]) for m in patch["model"]["materials"]
                              if "azureSlotId" in m.get("extras", {})}
        write_json(assets / patch["mesh"], patch.pop("model"))
        write_json(assets / patch["motion"], patch.pop("graph"))
    for level in levels:
        by_id = {n["id"]: n for n in level["nodes"]}
        for host, patch in rigs.items():
            target = by_id[host]
            resource = _one((r for r in level["resources"] if r["id"] == target["resourceId"]), "rig resource")
            resource["asset"] = "assets:/" + patch["mesh"]
            if equipment:
                target["materialSlots"] = {key: value for key, value in target["materialSlots"].items()
                                           if key in patch["slotNames"]}
            target["materialSlots"].update(patch["slots"])
            target["components"]["azure.animator"]["data"]["asset"] = "assets:/" + patch["motion"]
            if "state" in patch:
                target["components"]["azure.animator"]["data"]["state"] = patch["state"]
            for node in patch["hidden"]:
                by_id[node]["components"]["azure.renderable"]["data"]["visible"] = False
        for name, skin in skins.items():
            groups[name]["nodes"] = apply_skins(level["nodes"], skin)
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
