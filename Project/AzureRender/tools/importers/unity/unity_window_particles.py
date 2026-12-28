"""Publish opt-in source particle modules with their resident sky selectors."""

from copy import deepcopy
from hashlib import sha256
import json

from unity_particle_model import _material, _texture, clock_graph, particle_model
from unity_particle_atlas import layout
from unity_particle_modules import _positive, schedules
from unity_source import component
from unity_window_surfaces import _number


def _encode(document):
    return json.dumps(document, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()


def plan_particles(project, windows, materials, sequences, config):
    if not isinstance(config, dict) or not config or set(config) - windows.keys():
        raise ValueError("Expected particle rules for existing windows")
    plans, clocks, files = [], {}, {}
    total = 0
    for name, options in config.items():
        if set(options) - {"duration", "clock", "maximumBurst", "gravity", "gravitySpace", "materials", "overlays"}:
            raise ValueError("Unknown particle window option")
        duration = _number(options["duration"], .001, 86400)
        if options.get("clock") and (name not in sequences or abs(sequences[name]["duration"] - duration) > .00001):
            raise ValueError("Particle clock must match its sound sequence")
        renderers = windows[name]["renderers"]
        rules = options["materials"]
        # Authored overrides used local axes before gravitySpace existed.
        # Unity's gravityModifier instead scales global gravity, including
        # inherited ballistic displacement on end-of-life subemitters.
        space = options.get("gravitySpace", "local" if "gravity" in options else "world")
        if space not in ("local", "world"):
            raise ValueError("Expected local or world gravitySpace")
        gravity = [_number(x, -100, 100) for x in options.get("gravity", [0, -9.81, 0])]
        if len(gravity) != 3 or not isinstance(rules, dict) or not rules:
            raise ValueError("Expected gravity and particle material rules")
        limit = _positive(options.get("maximumBurst", 256), 4096)
        groups = schedules(renderers, materials, rules, duration, gravity, limit)
        matched, leaves = set(), {}
        for ordinal, (draw, mat, rule, data, slots, rect) in enumerate(groups):
            if space == "world" and (any(data["acceleration"]) or any(data.get("launchAcceleration", ()))):
                data["worldAcceleration"] = True
            atlas = layout(draw["particle"]["modules"])
            if atlas:
                data.update(atlasFrames=atlas["frames"], atlasCycles=atlas["cycles"])
            roots = slots * data.get("atlasFrames", 1)
            total += roots
            if total > 16384 or len(plans) >= 1024:
                raise ValueError("Particle views exceed the resident pool budget")
            matched.add(mat["name"])
            parent = "node-" + draw["transform"]
            leaf = "particle-" + draw["emitter"] + "-" + str(ordinal)
            if "birthSource" in data:
                data["birthSource"] = leaves[data["birthSource"]]
            leaves[draw["emitter"]] = leaf
            model = particle_model(project, draw, mat, rule, slots, duration, data["seed"], rect)
            payload = _encode(model)
            resource = "particle-" + sha256(payload).hexdigest()[:24]
            files[resource+".gltf"] = payload
            fields = {"azure.renderable": component("azure.renderable", {"visible": False})}
            if options.get("clock"):
                if name not in clocks:
                    clock = _encode(clock_graph(duration))
                    filename = "particle-clock-" + sha256(clock).hexdigest()[:24] + ".json"
                    files[filename] = clock
                    fields["azure.animator"] = component("azure.animator", {
                        "asset": "assets:/" + filename, "state": "Cycle", "enabled": True}, 4)
                    clocks[name] = {"node": leaf, "duration": duration}
                data["clockNode"] = clocks[name]["node"]
            fields["azure.particle-emitter"] = component("azure.particle-emitter", data)
            plans.append({"view": name, "node": {"id": leaf, "parentId": parent, "resourceId": resource,
                                                 "components": fields}, "slots": roots})
        if matched != rules.keys():
            raise ValueError("Unmatched particle material rule")
        overlays = options.get("overlays", {})
        found = set()
        for draw in renderers:
            if draw.get("emitter") or not draw.get("enabled") or len(draw["materials"]) != 1:
                continue
            mat = materials.get(draw["materials"][0], {})
            rule = overlays.get(mat.get("name"))
            if not rule:
                continue
            if len(draw["nodes"]) != 1 or mat["shaderName"] != rule["shader"]:
                raise ValueError("Expected a single static overlay binding")
            found.add(mat["name"])
            plans.append({"view": name, "overlay": draw["nodes"][0], "parent": "node-"+draw["transform"],
                          "image": _texture(project, mat, rule), "material": _material(mat, rule, [1, 1, 0, 0])})
        if found != overlays.keys():
            raise ValueError("Unmatched particle overlay")
    return {"plans": plans, "clocks": clocks, "files": files, "slots": total}


def _overlay(assets, plan, nodes, resources, files):
    leaf = nodes.get(plan["overlay"], {})
    if (leaf.get("parentId") != plan["parent"] or set(leaf.get("components", {})) != {"azure.renderable"}
            or leaf["components"]["azure.renderable"]["data"].get("visible") is not False):
        raise ValueError("Expected an inactive static overlay node")
    uri = resources[leaf["resourceId"]]["asset"]
    path = (assets / uri.removeprefix("assets:/")).resolve()
    if (not uri.startswith("assets:/") or path.parent != assets.resolve() or path.suffix != ".gltf"
            or not path.is_file() or path.stat().st_size > 64 << 20):
        raise ValueError("Expected a local overlay mesh")
    model = json.loads(path.read_bytes())
    primitives = [p for mesh in model["meshes"] for p in mesh["primitives"]]
    if (len(model["materials"]) != 1 or model["materials"][0]["name"] != plan["material"]["name"]
            or not primitives or any(p["material"] or "TEXCOORD_0" not in p["attributes"] for p in primitives)):
        raise ValueError("Overlay requires a single unambiguous UV surface")
    model.update(textures=[{"source": 0}], images=[plan["image"]], materials=[plan["material"]])
    if any("COLOR_0" not in p["attributes"] for p in primitives):
        model["materials"][0]["extras"]["azureRenderMaterial"]["surface"]["vertexColor"] = False
    data = _encode(model)
    resource = "particle-overlay-" + sha256(data).hexdigest()[:24]
    files[resource+".gltf"] = data
    return {"id": "overlay-"+plan["overlay"], "parentId": plan["parent"], "resourceId": resource,
            "components": {"azure.renderable": component("azure.renderable", {"visible": False})}}


def _check_birth_space(node, nodes):
    emitter = node["components"]["azure.particle-emitter"]["data"]
    if "birthSource" not in emitter:
        return
    target = nodes[emitter["birthSource"]]["parentId"]
    parent = node["parentId"]
    visited = set()
    while parent != target:
        if parent not in nodes or parent in visited:
            raise ValueError("Birth emitters require a shared transform")
        visited.add(parent)
        parent_node = nodes[parent]
        transform = parent_node.get("components", {}).get("azure.transform", {}).get("data", {})
        for name, value in (("translation", 0), ("rotation", 0), ("scale", 1)):
            if any(abs(_number(x, -1.e6, 1.e6) - value) > 1.e-5 for x in transform.get(name, [])):
                raise ValueError("Birth emitters require a shared transform")
        parent = parent_node.get("parentId")


def install_particles(assets, level, view, source):
    if not isinstance(view.get("scenery"), dict):
        raise ValueError("Particle clocks require a published scenery table")
    files = dict(source["files"])
    views = deepcopy(level["lightingVariants"]["skyViews"])
    entries = {item["name"]: item for item in views["entries"]}
    nodes = {n["id"]: n for n in level["nodes"]}
    resources = {r["id"]: r for r in level["resources"]}
    occupied = {item for v in entries.values() for item in v["activeNodes"]}
    extra, overlays = [], 0
    for plan in source["plans"]:
        entry = entries[plan["view"]]
        if "overlay" in plan:
            if plan["overlay"] in occupied:
                raise ValueError("Overlay is already controlled by a sky view")
            node = _overlay(assets, plan, nodes, resources, files)
            overlays += 1
        else:
            node = plan["node"]
            _check_birth_space(node, nodes)
            entry["sky"]["particleKind"] = 0
        if (node["id"] in nodes or node["id"] in occupied or
                "azure.transform" not in nodes.get(node["parentId"], {}).get("components", {})):
            raise ValueError("Missing or duplicate particle binding")
        nodes[node["id"]] = node
        extra.append(node)
        entry["activeNodes"].append(node["id"])
    added = []
    for filename in files:
        if filename.endswith(".gltf"):
            key = filename[:-5]
            if key in resources:
                raise ValueError("Particle resource is already installed")
            added.append({"id": key, "asset": "assets:/" + filename})
    written = []
    try:
        for filename, payload in files.items():
            path = assets / filename
            if path.is_symlink() or path.parent.resolve() != assets.resolve() or path.name != filename:
                raise ValueError("Invalid generated particle filename")
            if path.exists():
                if path.read_bytes() != payload:
                    raise ValueError("Particle asset already occupied")
                continue
            with path.open("xb") as stream:
                written.append(path)
                stream.write(payload)
    except Exception:
        for path in written:
            path.unlink(missing_ok=True)
        raise
    level["nodes"].extend(extra)
    level["resources"].extend(added)
    level["lightingVariants"]["skyViews"] = views
    view["scenery"]["particleClocks"] = source["clocks"]
    return {"pools": len(extra)-overlays, "overlays": overlays, "slots": source["slots"],
            "models": len(added), "clocks": len(source["clocks"])}
