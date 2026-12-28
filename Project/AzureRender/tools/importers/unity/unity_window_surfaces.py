"""Translate opted-in Unity window materials into native transparent glTF surfaces."""
from base64 import b64encode
from copy import deepcopy
from hashlib import sha256
import json
from math import isfinite
import struct

from unity_source import component

_QUAD = ("0000000000000000e000000000000000", "10210")


def _number(value, lo, hi):
    if isinstance(value, bool) or not isinstance(value, (int, float, str)):
        raise ValueError("Expected a numeric window parameter")
    n = float(value)
    if not isfinite(n) or not lo <= n <= hi:
        raise ValueError(f"Window parameter outside [{lo}, {hi}]")
    return n


def _property(source, kind, name):
    found = [row[name] for row in source["properties"].get(kind, []) if name in row]
    if len(found) != 1:
        raise ValueError(f"Missing or ambiguous window parameter: {name}")
    return found[0]


def _scalar(source, name, lo, hi):
    return _number(_property(source, "m_Floats", name), lo, hi)


def _vector(source, name, keys, lo, hi):
    row = _property(source, "m_Colors", name)
    return [_number(row.get(key), lo, hi) for key in keys]


def _uri(kind, data):
    return f"data:{kind};base64," + b64encode(data).decode("ascii")


def _height_map(project, source, key):
    texture = _property(source, "m_TexEnvs", key).get("m_Texture", {})
    path = project.resolve(texture)
    data = project.read(path)
    if path.suffix.lower() != ".png" or not data.startswith(b"\x89PNG\r\n\x1a\n") or len(data) > 16 << 20:
        raise ValueError("Expected a bounded local PNG height map")
    return {"uri": _uri("image/png", data)}


def _pane(project, source, rule):
    # Built-in unit quad. Position and orientation come from its source parent.
    xyz = (-.5,-.5,0, .5,-.5,0, .5,.5,0, -.5,.5,0)
    data = struct.pack("<20f6H", *xyz, 0,1, 1,1, 1,0, 0,0, 0,1,2, 0,2,3)
    flow = {"texture": 1, "primaryVelocity": [0, _scalar(source, "_DropSpeed", -64, 64)],
            "secondaryVelocity": [0, _scalar(source, "_SuputterSpeed", -64, 64)],
            "secondaryStrength": _number(rule["secondaryStrength"], 0, 1)}
    if "oscillationAxis" in rule:
        wave = [0, 0, _scalar(source, "_FlapSpeed", -1024, 1024)]
        wave[0 if rule["oscillationAxis"] == "u" else 1] = _scalar(source, "_FlapOffset", -1, 1)
        flow["oscillation"] = wave
    refraction = {"texture": 0, "uvTransform": _vector(source, "_Tiling", "rgba", -65536, 65536),
                  "flow": flow, "distortionStrength": _scalar(source, "_Recoil", 0, 1),
                  "contribution": .8, "brightness": 1}
    profile = {"schemaVersion": 2, "class": "generic", "features": ["scene-refraction"],
               "sceneRefraction": refraction}
    material = {"alphaMode": "BLEND", "doubleSided": True, "extras": {"azureRenderMaterial": profile},
                "pbrMetallicRoughness": {"baseColorFactor": [0, 0, 0, _number(rule["opacity"], 0, 1)],
                                         "metallicFactor": 0, "roughnessFactor": 1}}
    return {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
            "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1},
                                        "indices": 2, "material": 0}]}],
            "buffers": [{"uri": _uri("application/octet-stream", data), "byteLength": len(data)}],
            "bufferViews": [{"buffer": 0, "byteOffset": a, "byteLength": b}
                            for a, b in [(0, 48), (48, 32), (80, 12)]],
            "accessors": [{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3",
                           "min": [-.5,-.5,0], "max": [.5,.5,0]},
                          {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC2"},
                          {"bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR"}],
            "materials": [material], "samplers": [{"wrapS": 10497, "wrapT": 10497}],
            "textures": [{"source": i, "sampler": 0} for i in range(2)],
            "images": [_height_map(project, source, k) for k in ("_Drop", "_Suputter")]}


def _band(source, rule):
    low, high = [_scalar(source, k, -1e6, 1e6) for k in ("_BottomScale", "_TopScale")]
    if high <= low:
        raise ValueError("Inverted light band")
    centre = _scalar(source, "_Center", low, high)
    speeds = rule["phaseSpeeds"]
    if not isinstance(speeds, list) or len(speeds) != 3:
        raise ValueError("Expected three angular velocities")
    layer = {"role": "base", "sampleMode": "noise-band", "heights": [low, high],
             "peak": _number((centre - low) / (high - low), .001, .999),
             "lowerColor": _vector(source, "_BottomColor", "rgb", 0, 64),
             "upperColor": _vector(source, "_TopColor", "rgb", 0, 64),
             "contrast": _scalar(source, "_Contrast", 0, 1),
             "frequency": _scalar(source, "_NoiseScale", .0001, 1024),
             "displacement": _scalar(source, "_Scale", 0, 1024),
             "cellDensity": _scalar(source, "_CellDensity", .0001, 1024),
             "phaseSpeeds": [_number(v, -1024, 1024) for v in speeds], "reflectZ": True}
    surface = {"schemaVersion": 2, "lighting": "unlit", "layers": [layer],
               "tint": [1, 1, 1, 1], "blendTint": [0, 0, 0, 0], "vertexColor": True,
               "clock": {"rate": _scalar(source, "_TimeScale", -64, 64), "offsetSeconds": 0},
               "softIntersection": {"enabled": False, "distance": 1, "bias": 0},
               "highlightExpansion": {"threshold": 1, "gain": 0},
               "postExposureWeight": 1, "globalColorWeight": 1}
    profile = {"schemaVersion": 2, "class": "generic", "features": ["unlit-surface", "unlit-texture-layers"],
               "surface": surface}
    return {"name": source["name"], "alphaMode": "BLEND", "doubleSided": True,
            "extras": {"azureRenderMaterial": profile}}


def plan_surfaces(project, windows, materials, config):
    """Resolve only explicit material families. Window and object names carry no rendering rules."""
    fields = {"flow": {"shader", "opacity", "secondaryStrength"}, "band": {"shader", "phaseSpeeds"}}
    if not isinstance(config, dict) or set(config) - fields.keys():
        raise ValueError("Unknown window surface family")
    routes = {}
    for family, rule in config.items():
        optional = {"heightSpace"} if family == "band" else {"oscillationAxis"}
        if (not isinstance(rule, dict) or set(rule) - optional != fields[family]
                or rule.get("oscillationAxis", "u") not in ("u", "v")
                or rule.get("heightSpace", "world") not in ("world", "local", "bounds")):
            raise ValueError("Invalid surface rule for " + family)
        shader = rule["shader"]
        if not isinstance(shader, str) or not shader or shader in routes:
            raise ValueError("Missing or ambiguous window shader")
        routes[shader] = family
    plans, cache = [], {}
    for name, window in windows.items():
        for draw in window["renderers"]:
            if draw["type"] != "MeshRenderer" or not draw["enabled"]:
                continue
            for key in draw["materials"]:
                material = materials.get(key, {})
                kind = routes.get(material.get("shaderName"))
                if not kind:
                    continue
                if len(draw["materials"]) != 1:
                    raise ValueError("Window effect requires one material")
                mesh = draw["mesh"]
                if kind == "flow":
                    if len(draw["nodes"]) > 1 or (mesh.get("guid"), mesh.get("fileID")) != _QUAD:
                        raise ValueError("Flow requires a single built-in quad")
                    if key not in cache:
                        cache[key] = _pane(project, material, config[kind])
                else:
                    if len(draw["nodes"]) != 1:
                        raise ValueError("Light band requires one original mesh")
                    cache[key] = _band(material, config[kind])
                plans.append({"view": name, "kind": kind, "parent": "node-" + draw["transform"],
                              "binding": draw["nodes"], "value": cache[key],
                              "heightSpace": config[kind].get("heightSpace", "world")})
    if {p["kind"] for p in plans} != set(config):
        raise ValueError("No match for configured window material")
    return plans


def _world_band(material, nodes, parent):
    """Lift horizontal local height planes into the native world-Y domain."""
    result = deepcopy(material)
    layer = result["extras"]["azureRenderMaterial"]["surface"]["layers"][0]
    low, high = layer["heights"]
    seen = set()
    while parent:
        if parent in seen or parent not in nodes:
            raise ValueError("Invalid light band hierarchy")
        seen.add(parent)
        node = nodes[parent]
        data = node.get("components", {}).get("azure.transform", {}).get("data", {})
        rotation = data.get("rotation", [0, 0, 0])
        if any(abs((_number(rotation[i], -1e6, 1e6) + 180) % 360 - 180) > 1e-4 for i in (0, 2)):
            raise ValueError("Local light band requires horizontal height planes")
        scale = _number(data.get("scale", [1, 1, 1])[1], 1e-7, 1e6)
        origin = _number(data.get("translation", [0, 0, 0])[1], -1e6, 1e6)
        low, high = origin + scale * low, origin + scale * high
        parent = node.get("parentId")
    layer["heights"] = [_number(v, -1e6, 1e6) for v in (low, high)]
    return result


def _fit_band(material, model, primitives):
    # The authored peak is already normalized in the source height domain.
    # Refit the two zero-alpha endpoints without changing the color ramp.
    parts = model.get("nodes", [])
    if (len(parts) != 1 or parts[0].get("mesh") != 0 or len(model["meshes"]) != 1
            or set(parts[0]).intersection({"translation", "rotation", "scale", "matrix", "skin"})):
        raise ValueError("Band bounds require a single untransformed mesh")
    spans = []
    for p in primitives:
        i = p["attributes"].get("POSITION")
        if type(i) is not int or not 0 <= i < len(model.get("accessors", [])):
            raise ValueError("Missing band position accessor")
        a = model["accessors"][i]
        if a.get("type") != "VEC3" or any(len(a.get(key, ())) != 3 for key in ("min", "max")):
            raise ValueError("Expected band position bounds")
        low, high = (_number(a[key][1], -1e6, 1e6) for key in ("min", "max"))
        if low > high:
            raise ValueError("Invalid band position bounds")
        spans.append((low, high))
    bottom, top = min(s[0] for s in spans), max(s[1] for s in spans)
    if top - bottom < 1e-4:
        raise ValueError("Empty band height interval")
    result = deepcopy(material)
    result["extras"]["azureRenderMaterial"]["surface"]["layers"][0]["heights"] = [bottom, top]
    return result


def _band_model(assets, nodes, resources, plan):
    leaf = nodes.get(plan["binding"][0], {})
    draw = leaf.get("components", {}).get("azure.renderable", {})
    if (leaf.get("parentId") != plan["parent"] or draw.get("data", {}).get("visible") is not False
            or set(leaf.get("components", {})) != {"azure.renderable"}):
        raise ValueError("Expected an inactive static band renderer at the original transform")
    uri = resources.get(leaf.get("resourceId"), {}).get("asset", "")
    path = (assets / uri.removeprefix("assets:/")).resolve()
    if (not uri.startswith("assets:/") or path.parent != assets.resolve() or path.suffix != ".gltf"
            or not path.is_file() or path.stat().st_size > 64 << 20):
        raise ValueError("Expected one local band model")
    model = json.loads(path.read_bytes())
    material = plan["value"]
    primitives = [p for mesh in model["meshes"] for p in mesh["primitives"]]
    if (len(model["materials"]) != 1 or model["materials"][0].get("name") != material["name"]
            or not primitives or any(p.get("material") != 0 or "COLOR_0" not in p["attributes"] for p in primitives)):
        raise ValueError("Source band must retain its mesh colors and single surface")
    if plan.get("heightSpace") == "bounds":
        material = _fit_band(material, model, primitives)
    if plan.get("heightSpace") in ("local", "bounds"):
        material = _world_band(material, nodes, plan["parent"])
    model["materials"] = [material]
    return model


def _guard_flow_bindings(plans, levels, view):
    """Check source visibility before combining bakes can hide a conflicting renderer."""
    targets = {}
    for plan in plans:
        if plan["kind"] != "flow" or not plan["binding"]:
            continue
        key, = plan["binding"]
        if key in targets:
            raise ValueError("Duplicate flow binding: " + key)
        targets[key] = plan["parent"]
    if not targets:
        return

    def referenced(value):
        if isinstance(value, dict):
            return any(key in targets or referenced(v) for key, v in value.items())
        if isinstance(value, list):
            return any(referenced(v) for v in value)
        return isinstance(value, str) and value in targets

    if referenced(view):
        raise ValueError("Canvas controls a flow source")
    for level in levels:
        pending = set(targets)
        resources = {r["id"] for r in level["resources"]}
        if referenced({k: v for k, v in level.items() if k not in ("nodes", "resources")}):
            raise ValueError("Selector controls a flow source")
        for node in level["nodes"]:
            key = node["id"]
            components = node.get("components", {})
            if node.get("parentId") in targets or referenced(components):
                raise ValueError("Flow source must be an unreferenced leaf")
            if key in targets:
                if (key not in pending or node.get("parentId") != targets[key]
                        or node.get("resourceId") not in resources or set(components) != {"azure.renderable"}
                        or components["azure.renderable"].get("data", {}).get("visible") is not False):
                    raise ValueError("Flow source must be an inactive static quad: " + key)
                pending.remove(key)
        if pending:
            raise ValueError("Missing flow source: " + min(pending))


def install_surfaces(assets, level, plans, *, bakes=(), view=None):
    """Attach hidden leaves to the resident selector. Keep the independent bakes unchanged."""
    _guard_flow_bindings(plans, [*bakes, level], view)
    candidate = dict(level, resources=list(level["resources"]), nodes=list(level["nodes"]),
                     lightingVariants=dict(level["lightingVariants"]))
    views = deepcopy(candidate["lightingVariants"]["skyViews"])
    candidate["lightingVariants"]["skyViews"] = views
    entries = {e["name"]: e for e in views["entries"]}
    nodes = {n["id"]: n for n in candidate["nodes"]}
    resources = {r["id"]: r for r in candidate["resources"]}
    controlled = {m for e in entries.values() for m in e["activeNodes"]}
    files, generated = {}, set()
    counts = {"flow": 0, "band": 0}
    for plan in plans:
        kind, parent = plan["kind"], plan["parent"]
        entry = entries.get(plan["view"])
        leaf = "window-" + kind + "-" + parent
        if (entry is None or "azure.transform" not in nodes.get(parent, {}).get("components", {})
                or leaf in nodes or leaf in generated or controlled.intersection(plan["binding"])):
            raise ValueError("Missing or overlapping window binding: " + leaf)
        model = plan["value"]
        if kind == "band":
            model = _band_model(assets, nodes, resources, plan)
            entry["sky"]["aurora"] = 0
        data = json.dumps(model, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()
        resource = "window-" + kind + "-" + sha256(data).hexdigest()[:24]
        if resource in resources or (resource in files and files[resource] != data):
            raise ValueError("Window mesh resource conflict")
        if resource not in files:
            candidate["resources"].append({"id": resource, "asset": "assets:/" + resource + ".gltf"})
            files[resource] = data
        generated.add(leaf)
        candidate["nodes"].append({"id": leaf, "name": leaf, "resourceId": resource, "parentId": parent,
            "components": {"azure.renderable": component("azure.renderable", {"visible": False})}})
        entry["activeNodes"].append(leaf)
        counts[kind] += 1
    written = []
    try:
        for key, payload in files.items():
            path = assets / (key + ".gltf")
            if path.is_symlink():
                raise ValueError("Window asset cannot be a symlink")
            if path.exists():
                if path.read_bytes() != payload:
                    raise ValueError("Window asset already occupied")
                continue
            with path.open("xb") as stream:
                written.append(path)
                stream.write(payload)
    except Exception:
        for path in written:
            path.unlink(missing_ok=True)
        raise
    level.update(candidate)
    return dict(counts, models=sorted(files))
