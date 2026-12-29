"""Derive flow and band shader controls from the same inventory used by the particle importer."""
from hashlib import sha256
import json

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


def bind_source_surfaces(compiler, options, report):
    rules = options["scenery"]
    if "sourceSurfaces" not in rules:
        return
    if "surfaces" in rules or "windowSurfaces" in options:
        raise ValueError("Select one source of window materials")
    raw = (compiler.output / "window-sources.json").read_bytes()
    if sha256(raw).hexdigest() != report["sha256"]:
        raise ValueError("Window inventory changed during assembly")
    data, routes = json.loads(raw), _routes(rules["sourceSurfaces"])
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
