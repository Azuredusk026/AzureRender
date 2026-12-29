"""Derive flow and band shader controls from the same inventory used by the particle importer."""
from hashlib import sha256
import json

import numpy as np

from unity_window_surfaces import plan_surfaces


def _fields(material, table):
    values = {}
    for row in material["properties"].get(table, ()):
        if values.keys() & row.keys():
            raise ValueError("Ambiguous window material property")
        values.update(row)
    return values


def _controls(family, route, material):
    colors = _fields(material, "m_Colors")
    if family == "band":
        # A single _TimeScale drives all phases unless the source specifies per-phase rates.
        rates = colors.get("_PhaseSpeeds")
        return dict(route, phaseSpeeds=[rates.get(k) for k in "rgb"] if rates is not None else [1.] * 3)
    values = _fields(material, "m_Floats")
    base = colors.get("_BaseColor", colors.get("_Color", {}))
    alpha = values.get("_Opacity", base.get("a", 1.))
    secondary = values.get("_SuputterStrength", values.get("_SecondaryStrength", 1.))
    return dict(route, opacity=alpha, secondaryStrength=secondary)


def _routes(spec):
    permitted = {"band": {"shader", "heightSpace"}, "flow": {"shader", "oscillationAxis"}}
    if not isinstance(spec, dict) or not spec or spec.keys() - permitted.keys():
        raise ValueError("Invalid window shader routes")
    routes = {}
    for family, route in spec.items():
        if (not isinstance(route, dict) or route.keys() - permitted[family]
                or not isinstance(route.get("shader"), str) or not route["shader"] or route["shader"] in routes):
            raise ValueError("Invalid window shader route " + family)
        routes[route["shader"]] = family, route
    return routes


def _image_aliases(compiler, windows, plans, lighting, levels):
    """Give an authored selectable image ownership of coincident static copies in time roots."""
    from unity_environment import transform_matrix
    from unity_source_scenarios import apply_visibility

    def key(draw):
        mesh = draw.get("mesh", {})
        if (draw["type"] != "MeshRenderer" or not draw["enabled"] or not draw["nodes"]
                or not mesh.get("guid") or not draw["materials"] or None in draw["materials"]):
            return None
        return draw["name"], mesh["guid"], str(mesh["fileID"]), tuple(draw["materials"])

    scenarios = lighting.audit["scenarios"]
    periods = {name.casefold(): name for name in scenarios}
    owners = {}
    for plan in plans:
        name = plan["view"]
        if name.casefold() in periods:
            continue
        for draw in windows[name]["renderers"]:
            identity = key(draw)
            if identity and draw["nodes"] == plan["bindings"] and "node-" + draw["transform"] == plan["parent"]:
                owners.setdefault(identity, []).append((name, draw, transform_matrix(compiler, draw["transform"])))
    aliases, affected = [], {}
    for name, window in windows.items():
        period = periods.get(name.casefold())
        if period is None:
            continue
        visible = scenarios[period]["visibility"]
        for draw in window["renderers"]:
            matches = owners.get(key(draw))
            if not matches or not all(visible.get(x) for x in draw["nodes"]):
                continue
            world = transform_matrix(compiler, draw["transform"])
            # Unity serializes each local matrix separately, with float32 roundoff under parents.
            exact = [(owner, source) for owner, source, matrix in matches
                     if source["transform"] != draw["transform"]
                     and np.allclose(matrix, world, rtol=1e-6, atol=1e-5)]
            if len(exact) != 1:
                continue
            owner, source = exact[0]
            aliases.append({"period": period, "owner": owner, "renderer": source["renderer"],
                            "alias": draw["renderer"], "nodes": draw["nodes"]})
            patch = dict.fromkeys(draw["nodes"], False)
            visible.update(patch)
            affected.setdefault(period, {}).update(patch)
    for level in levels:
        period = level.get("lightingScenario", {}).get("preset")
        if period in affected:
            apply_visibility(level, affected[period])
    return aliases


def bind_source_surfaces(compiler, options, report, *, lighting=None, levels=()):
    rules = options["scenery"]
    images = options.get("windowImages") if lighting else None
    if "sourceSurfaces" not in rules and not images:
        return
    if "sourceSurfaces" in rules and ("surfaces" in rules or "windowSurfaces" in options):
        raise ValueError("Select one source of window materials")
    raw = (compiler.output / "window-sources.json").read_bytes()
    if sha256(raw).hexdigest() != report["sha256"]:
        raise ValueError("Window inventory changed during assembly")
    data = json.loads(raw)
    if images:
        aliases = _image_aliases(compiler, data["windows"], images, lighting, levels)
        if aliases:
            report["imageOwners"] = aliases
    if "sourceSurfaces" not in rules:
        return
    routes = _routes(rules["sourceSurfaces"])
    windows, materials = data["windows"], data["materials"]
    active = dict.fromkeys(key for window in windows.values() for draw in window["renderers"]
                           if draw["type"] == "MeshRenderer" and draw["enabled"] for key in draw["materials"]
                           if key is not None)
    plans, audit = [], {}
    for key in active:
        if key not in materials:
            raise ValueError("Missing window material " + str(key))
        material = materials[key]
        binding = routes.get(material.get("shaderName"))
        if not binding:
            continue
        family, route = binding
        rule = _controls(family, route, material)
        group = plan_surfaces(compiler.project, windows, {key: material}, {family: rule})
        plans.extend(group)
        record = audit[key] = {"kind": family, "bindings": len(group)}
        if family == "flow":
            # Full transmission is defined up to the native contribution limit. A Unity
            # opaque scene-color pass must still sample the background at unit alpha.
            pane = group[0]["value"]["materials"][0]
            tint = pane["pbrMetallicRoughness"]["baseColorFactor"]
            optical = pane["extras"]["azureRenderMaterial"]["sceneRefraction"]
            record["alpha"] = tint[3]
            tint[3] = min(tint[3], optical["contribution"])
            record.update(surfaceAlpha=tint[3], secondaryStrength=optical["flow"]["secondaryStrength"])
        else:
            surface = group[0]["value"]["extras"]["azureRenderMaterial"]["surface"]
            record.update(rate=surface["clock"]["rate"], phaseSpeeds=surface["layers"][0]["phaseSpeeds"])
    if {p["kind"] for p in plans} != set(rules["sourceSurfaces"]):
        raise ValueError("Missing enabled window shader")
    options["windowSurfaces"] = plans
    report["sourceSurfaces"] = audit
