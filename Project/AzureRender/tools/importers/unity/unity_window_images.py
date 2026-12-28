"""Opt-in native unlit surfaces and time-of-day texture variants for sky meshes."""

from copy import deepcopy
from hashlib import sha256
import json

from unity_particle_model import _texture
from unity_source import component
from unity_window_surfaces import _number, _vector, _scalar


def _layer(index, role="base", mode="rgba"):
    return {"role": role, "texture": index, "sampleMode": mode,
            "uv": {"set": 0, "scaleOffset": [1, 1, 0, 0], "rotation": [1, 0, 0, 1], "speed": [0, 0]}}


def _unlit(source, texture, tint, additive, mask=False):
    profile = {"schemaVersion": 2, "class": "generic", "features": ["unlit-surface"],
               "surface": {"schemaVersion": 1, "lighting": "unlit"}}
    pbr = {"baseColorTexture": {"index": texture}, "baseColorFactor": list(tint)}
    cutout = _scalar(source, "_AlphaClip", 0, 1) == 1
    transparent = _scalar(source, "_Surface", 0, 1) == 1
    result = {"name": source["name"], "pbrMetallicRoughness": pbr,
              "alphaMode": "MASK" if cutout else "BLEND" if transparent else "OPAQUE",
              "doubleSided": _scalar(source, "_Cull", 0, 2) == 0,
              "extras": {"azureRenderMaterial": profile}}
    if cutout:
        result["alphaCutoff"] = _scalar(source, "_Cutoff", 0, 1)
    if additive or mask:
        if cutout:
            raise ValueError("Layered sky surface cannot own alpha clipping")
        layers = [_layer(texture)]
        if mask:
            layers.append(_layer(texture+1, "mask", mask))
        result["alphaMode"] = "BLEND"
        pbr["baseColorFactor"] = [1, 1, 1, 1]
        profile["features"].append("unlit-texture-layers")
        profile["surface"] = {
            "schemaVersion": 2, "lighting": "unlit", "layers": layers, "tint": tint,
            "composite": "additive" if additive else "alpha", "blendTint": [1, 1, 1, 1],
            "depthCompare": "less-or-equal" if additive else "less",
            "clock": {"rate": 1, "offsetSeconds": 0},
            "softIntersection": {"enabled": False, "distance": 1, "bias": 0},
            "highlightExpansion": {"threshold": 1, "gain": 0},
            "postExposureWeight": 1, "globalColorWeight": 1}
    return result


def _period_layer(source, option, mask):
    if (not isinstance(option, dict) or not isinstance(option.get("tint"), str)
            or "index" not in option or option.keys() - {"index", "tint", "gain"}):
        raise ValueError("Expected a palette slot, source tint and optional linear RGB gain")
    tint = _vector(source, option["tint"], "rgba", 0, 64)
    gain = option.get("gain", [1, 1, 1])
    if not isinstance(gain, list) or len(gain) != 3:
        raise ValueError("Invalid window period RGB gain")
    for i, value in enumerate(gain):
        tint[i] *= _number(value, 0, 16)
    additive = _scalar(source, "_DstBlend", 0, 10) == 1
    if mask or additive:
        if max(tint) > 64:
            raise ValueError("Layer tint exceeds the unlit profile range")
        return _unlit(source, 0, tint, additive, mask)
    # glTF base color factors are clamped to one during texture decode.
    # Keep alpha and its cutout threshold intact while carrying HDR in radiance.
    scale = max(1, *tint[:3])
    if scale > 16 or tint[3] > 1:
        raise ValueError("Window period exceeds the base material range")
    layer = _unlit(source, 0, [c / scale for c in tint[:3]] + tint[3:], False)
    if scale > 1:
        layer["extras"]["azureRenderMaterial"]["radianceScale"] = scale
    return layer


def plan_window_images(project, windows, materials, config):
    if not config or not isinstance(config, dict) or set(config) - windows.keys():
        raise ValueError("Expected image rules for existing windows")
    plans = []
    for key, options in config.items():
        names = options["materials"]
        if (not isinstance(names, list) or not names or not all(isinstance(n, str) and n for n in names)
                or len(set(names)) != len(names)):
            raise ValueError("Expected unique source sky materials")
        matches = []
        for draw in windows[key]["renderers"]:
            if draw["type"] != "MeshRenderer" or not draw["enabled"]:
                continue
            rows = [materials.get(k, {}) for k in draw["materials"]]
            if [m.get("name") for m in rows] == names:
                matches.append((draw, rows))
        if len(matches) != 1:
            raise ValueError("Expected one matching sky renderer")
        draw, rows = matches[0]
        if any(m["shaderName"] != options["shader"] for m in rows) or len(draw["nodes"]) > 1:
            raise ValueError("Ambiguous sky shader or source mesh")
        periods = options.get("periods", {})
        if (not isinstance(periods, dict) or (options.get("mask") and not periods)
                or ("maskMode" in options and not options.get("mask"))
                or (periods and (len(rows) != 1 or len(periods) > 32))):
            raise ValueError("A period surface requires one material and an optional mask")
        images = [_texture(project, m, {"texture": options["texture"]}) for m in rows]
        layers = {}
        if periods:
            mode = False
            if options.get("mask"):
                images.append(_texture(project, rows[0], {"texture": options["mask"]}))
                mode = options.get("maskMode", "red-as-alpha")
                if mode not in ("red-as-alpha", "rgba"):
                    raise ValueError("Invalid sky alpha mask mode")
            for period, option in periods.items():
                layers[period] = [_period_layer(rows[0], option, mode)]
        else:
            layers[None] = [_unlit(m, i, _vector(m, "_BaseColor", "rgba", 0, 64),
                                    _scalar(m, "_DstBlend", 0, 10) == 1) for i, m in enumerate(rows)]
        plans.append({"view": key, "bindings": list(draw["nodes"]), "parent": "node-"+draw["transform"],
                      "names": names, "images": images, "layers": layers, "periods": periods,
                      "replace": list(options.get("replace", []))})
    return plans


def _model(assets, resources, leaf):
    uri = resources[leaf["resourceId"]]["asset"]
    path = (assets / uri.removeprefix("assets:/")).resolve()
    if (not uri.startswith("assets:/") or path.parent != assets.resolve() or path.suffix != ".gltf"
            or not path.is_file() or path.stat().st_size > 64 << 20):
        raise ValueError("Expected a local sky model")
    model = json.loads(path.read_bytes())
    primitives = [p for mesh in model["meshes"] for p in mesh["primitives"]]
    if not primitives or any("TEXCOORD_0" not in p["attributes"] for p in primitives):
        raise ValueError("Sky layer requires UV0")
    return model


def install_window_images(assets, level, view, plans):
    table = level["lightingVariants"]
    views = deepcopy(table["skyViews"])
    entries = {e["name"]: e for e in views["entries"]}
    presets = {v["lightingScenario"]["preset"] for v in table["entries"]}
    nodes = {v["id"]: v for v in level["nodes"]}
    resources = {v["id"]: v for v in level["resources"]}
    added, files, switches = [], {}, {}
    for plan in plans:
        key = plan["view"]
        entry = entries[key]
        matches = [n for n in nodes.values() if n.get("resourceId") and n.get("parentId") == plan["parent"]
                   and (not plan["bindings"] or n["id"] in plan["bindings"])]
        if len(matches) != 1 or set(matches[0].get("components", {})) != {"azure.renderable"}:
            raise ValueError("Expected one static sky image at the authored transform")
        leaf = matches[0]
        model = _model(assets, resources, leaf)
        slots = {p.get("material") for mesh in model["meshes"] for p in mesh["primitives"]}
        if (slots != set(range(len(slots))) or len(slots) > len(plan["names"])
                or plan["names"] != [m["name"] for m in model["materials"]]
                or "skins" in model or "animations" in model):
            raise ValueError("Source sky material slots do not match")
        # Unity draws excess material slots on the final submesh. Reuse
        # the same index and vertex accessors, preserving the depth owner.
        if len(slots) < len(plan["names"]):
            primitives = model["meshes"][0]["primitives"]
            if len(model["meshes"]) != 1 or [p["material"] for p in primitives] != list(range(len(slots))):
                raise ValueError("Ambiguous final sky submesh")
            last = primitives[-1]
            primitives.extend(dict(last, material=i) for i in range(len(slots), len(plan["names"])))
        if plan["parent"] not in nodes:
            raise ValueError("Missing sky image parent")
        if plan["periods"]:
            if set(plan["periods"]) != presets or not isinstance(view.get("scenery"), dict):
                raise ValueError("Incomplete lighting palette for the sky view")
            switches[key] = {}
        targets = []
        for nid in entry["activeNodes"]:
            if nid == leaf["id"]:
                targets.append(nid)
            elif plan["replace"]:
                other = _model(assets, resources, nodes[nid])
                if [m["name"] for m in other["materials"]] == plan["replace"]:
                    targets.append(nid)
        if len(targets) != 1:
            raise ValueError("Expected exactly one original sky selection")
        entry["activeNodes"].remove(targets[0])
        model["images"] = plan["images"]
        model["textures"] = [{"source": i} for i in range(len(plan["images"]))]
        for index, (period, materials) in enumerate(plan["layers"].items()):
            model["materials"] = materials
            data = json.dumps(model, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()
            resource = "window-image-" + sha256(data).hexdigest()[:24]
            nid = "window-image-" + leaf["id"] + "-" + str(index)
            if resource in resources or nid in nodes:
                raise ValueError("Sky image identity collision")
            files[resource] = data
            node = {"id": nid, "parentId": plan["parent"], "resourceId": resource,
                    "components": {"azure.renderable": component("azure.renderable", {"visible": False})}}
            nodes[nid] = node
            added.append(node)
            if period is None:
                entry["activeNodes"].append(nid)
            else:
                env = plan["periods"][period]["index"]
                if type(env) is not int or not 0 <= env < len(presets):
                    raise ValueError("Invalid environment palette slot")
                switches[key][period] = {"id": nid, "index": env}
        if plan["periods"] and len({row["index"] for row in switches[key].values()}) != len(presets):
            raise ValueError("Duplicate environment palette slot")
    written = []
    try:
        for resource, data in files.items():
            path = assets / (resource+".gltf")
            if path.is_symlink() or (path.exists() and path.read_bytes() != data):
                raise ValueError("Window image asset already occupied")
            if not path.exists():
                with path.open("xb") as stream:
                    written.append(path)
                    stream.write(data)
    except Exception:
        for p in written:
            p.unlink(missing_ok=True)
        raise
    level["resources"].extend({"id": k, "asset": "assets:/"+k+".gltf"} for k in files)
    level["nodes"].extend(added)
    table["skyViews"] = views
    if switches:
        view["scenery"]["periodSurfaces"] = switches
    return {"nodes": len(added), "models": len(files), "palettes": len(switches)}
