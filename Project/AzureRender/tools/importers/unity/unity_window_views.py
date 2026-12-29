"""Typed, independent windows for resident lighting packages."""
from copy import deepcopy
from math import isfinite


_SCALARS = {
    "backgroundScale": (0, 16),
    "cloudCoverage": (0, 1), "starIntensity": (0, 8), "horizon": (-.75, .75),
    "cloudDepth": (0, 1), "cloudSoftness": (.25, 6), "starClustering": (0, 1),
    "cloudBankHeight": (0, 1), "cloudBankVariation": (0, 1), "cloudBankOpacity": (0, 1),
    "cloudLighting": (0, 1), "cloudSunHighlightFalloff": (.1, 256),
    "starDensity": (0, 3), "gradientMix": (0, 1), "aurora": (0, 4), "cityLights": (0, 4),
    "particleDensity": (0, 1), "particleSize": (.25, 3), "particleSpeed": (0, 4), "wind": (-2, 2),
}
_INTEGERS = {"particleKind": 6, "seed": 4095}
_RGB = {"zenithColor": 8, "horizonColor": 8, "particleTint": 4, "cloudColor": 64,
        "cloudHighlightColor": 64, "highAltitudeCloudColor": 64, "hazeColor": 64}


def sky_parameters(data, context):
    """Validate fields shared by the sky layer and a sparse view patch."""
    if not isinstance(data, dict):
        raise ValueError(f"{context} requires a sky object")

    def number(value, low, high):
        return type(value) in (int, float) and low <= value <= high and isfinite(value)

    result = {}
    for field, raw in data.items():
        if field in _SCALARS and number(raw, *_SCALARS[field]):
            result[field] = float(raw)
        elif field in _INTEGERS and type(raw) is int and 0 <= raw <= _INTEGERS[field]:
            result[field] = raw
        elif (field == "cloudLightDirection" and isinstance(raw, list) and len(raw) == 3
              and all(number(v, -1, 1) for v in raw) and sum(v*v for v in raw) > 1e-8):
            result[field] = list(map(float, raw))
        elif (field in _RGB and isinstance(raw, list) and len(raw) == 3
              and all(number(v, 0, _RGB[field]) for v in raw)):
            result[field] = list(map(float, raw))
        else:
            raise ValueError(f"Invalid or unknown sky field {context}.{field}")
    return result


def cloud_lighting(atmosphere, ambient_intensity):
    """Preserve linear cloud radiance separately from the ambient-light gain."""
    source = {"cloudColor": "cloudColor", "cloudHighlightColor": "cloudHighlightColor",
              "highAltitudeCloudColor": "highAltitudeCloudColor", "hazeColor": "ambientLightHorizonColor"}
    if not all(key in atmosphere for key in source.values()):
        return {}
    try:
        values = {key: [float(atmosphere[name][k]) for k in "rgb"] for key, name in source.items()}
        values["cloudSunHighlightFalloff"] = float(atmosphere.get("cloudSunHighlightFalloff", 16.))
    except (KeyError, TypeError, ValueError, OverflowError) as error:
        raise ValueError("Invalid cloud radiance") from error
    # The source multiplies the ambient probe only. The native sky pass
    # multiplies both probe and backdrop, so compensate on the backdrop.
    if ambient_intensity > 0:
        values["backgroundScale"] = min(16., 1. / ambient_intensity)
    values["cloudLighting"] = 1.
    return sky_parameters(values, "atmosphere")


def _renderers(nodes, paths, name):
    """Resolve exact hierarchy suffixes once, before compacting hidden draws."""
    if not isinstance(paths, list):
        raise ValueError(f"Expected subtree paths in sky view {name}")
    by_parent = {}
    for node in nodes.values():
        by_parent.setdefault(node.get("parentId"), []).append(node)
    resolved = set()
    for path in paths:
        if (not isinstance(path, list) or not 1 <= len(path) <= 64
                or not all(isinstance(item, str) and item for item in path)):
            raise ValueError(f"Invalid subtree path in sky view {name}")
        candidates = [node for node in nodes.values() if node.get("name") == path[0]]
        for segment in path[1:]:
            candidates = [child for parent in candidates for child in by_parent.get(parent["id"], ())
                          if child.get("name") == segment]
        if len(candidates) != 1:
            raise ValueError(f"Expected one subtree for {name}: {path}")
        seen = set()
        before = len(resolved)
        while candidates:
            node = candidates.pop()
            key = node["id"]
            if key in seen:
                raise ValueError(f"Cycle in sky view {name}")
            seen.add(key)
            if node.get("resourceId") and "azure.renderable" in node.get("components", {}):
                if key in resolved:
                    raise ValueError(f"Overlapping subtrees in sky view {name}")
                resolved.add(key)
            candidates.extend(by_parent.get(key, ()))
        if len(resolved) == before:
            raise ValueError(f"Empty renderer subtree for {name}: {path}")
    return sorted(resolved)


def install_sky_views(level, spec):
    """Install one selector and sparse patches, with no duplicated baked nodes."""
    if (not isinstance(spec, dict) or type(spec.get("schemaVersion")) is not int
            or spec["schemaVersion"] != 1 or set(spec) != {"schemaVersion", "selector", "initial", "entries"}):
        raise ValueError("Expected a version 1 sky view profile")
    lighting = level.get("lightingVariants")
    if not isinstance(lighting, dict) or "skyViews" in lighting:
        raise ValueError("Expected resident lighting without a sky selector")
    nodes = {node["id"]: node for node in level["nodes"]}
    if len(nodes) != len(level["nodes"]):
        raise ValueError("Duplicate resident node id")
    selector = spec["selector"]
    if (not isinstance(selector, str) or not selector.strip() or len(selector.encode()) > 128
            or selector in nodes or selector == lighting["selector"]):
        raise ValueError("Sky selector must have a distinct node id")
    controlled = {node for bake in lighting["entries"] for node in bake["activeNodes"]}
    entries, targets = [], {}
    if not isinstance(spec["entries"], list) or not 2 <= len(spec["entries"]) <= 32:
        raise ValueError("Expected two to 32 sky views")
    for index, row in enumerate(spec["entries"]):
        if not isinstance(row, dict) or set(row) - {"name", "sky", "activeNodes", "activeSubtrees"}:
            raise ValueError(f"Invalid sky view at index {index}")
        name = row.get("name")
        if not isinstance(name, str) or not name.strip() or len(name.encode()) > 128 or name in targets:
            raise ValueError(f"Invalid or repeated sky view name at index {index}")
        data = sky_parameters(row.get("sky"), "skyViews." + name)
        members = row.get("activeNodes", [])
        if not isinstance(members, list) or not all(isinstance(m, str) for m in members):
            raise ValueError(f"Expected a list of node ids in sky view {name}")
        members = members + _renderers(nodes, row["activeSubtrees"], name) if "activeSubtrees" in row else members
        if len(set(members)) != len(members):
            raise ValueError(f"Invalid or duplicate activeNodes in sky view {name}")
        for member in members:
            node = nodes.get(member, {})
            if (member in controlled or not node.get("resourceId")
                    or "azure.renderable" not in node.get("components", {})):
                raise ValueError(f"Sky view {name} requires an independent renderer: {member}")
        targets[name] = index
        entries.append({"name": name, "sky": data, "activeNodes": list(members)})
    if not isinstance(spec["initial"], str) or spec["initial"] not in targets:
        raise ValueError("Unknown initial sky view")
    initial = targets[spec["initial"]]
    level["nodes"].append({"id": selector, "components": {
        "azure.transform": {"type": "azure.transform", "version": 1, "data": {}},
        "azure.lighting-selector": {"type": "azure.lighting-selector", "version": 1, "data": {"index": initial}},
    }})
    lighting["skyViews"] = {"selector": selector, "entries": entries}
    return {"selector": selector, "targets": targets, "initial": initial}


def restore_sky_views(level, spec, source):
    """Attach views to a compacted export, retaining its live HUD, actors and equipment.

    The complete bake supplies only missing, previously hidden static draw leaves.
    Reject changed transforms, dangling bindings and mismatched resource identities.
    """
    def index(doc, field):
        rows = doc[field]
        result = {row["id"]: row for row in rows}
        if len(result) != len(rows):
            raise ValueError("Ambiguous sky view " + field)
        return result

    nodes, draws = index(level, "nodes"), index(source, "nodes")
    resources, assets = index(level, "resources"), index(source, "resources")
    children = {n.get("parentId") for n in source["nodes"]}
    complete = dict(source, nodes=list(source["nodes"]), lightingVariants=dict(source["lightingVariants"]))
    install_sky_views(complete, spec)
    expected = complete["lightingVariants"]["skyViews"]
    keys = {key for entry in expected["entries"] for key in entry["activeNodes"]}
    for key in sorted(keys):
        draw = draws[key]
        parent, visited = draw.get("parentId"), set()
        while parent is not None:
            if parent in visited or parent not in nodes or nodes[parent] != draws.get(parent):
                raise ValueError(f"Changed sky view hierarchy for {key}")
            visited.add(parent)
            parent = nodes[parent].get("parentId")
        resource = draw["resourceId"]
        if resource not in assets or (resource in resources and assets[resource] != resources[resource]):
            raise ValueError(f"Inconsistent sky view resource for {key}")
        if key in nodes:
            if nodes[key] != draw or resource not in resources:
                raise ValueError(f"Changed sky view renderer for {key}")
            continue
        components = draw["components"]
        if (key in children or set(components) != {"azure.renderable"}
                or components["azure.renderable"].get("data", {}).get("visible") is not False):
            raise ValueError(f"Only hidden static sky leaves can be restored: {key}")
        nodes[key] = deepcopy(draw)
        if resource not in resources:
            resources[resource] = deepcopy(assets[resource])
    candidate = dict(level, nodes=list(nodes.values()), resources=list(resources.values()),
                     lightingVariants=dict(level["lightingVariants"]))
    controls = install_sky_views(candidate, spec)
    if candidate["lightingVariants"]["skyViews"] != expected:
        raise ValueError("Sky view resolution differs between full and compacted exports")
    level.update(candidate)
    return controls
