"""Infer particle groups from a validated Unity window inventory and shader profiles."""
from hashlib import sha256
import json
import math


def _preset(material, spec, overlay=False):
    shader = material.get("shaderName")
    if shader not in spec["shaders"]:
        raise ValueError("Unmapped particle shader " + str(shader))
    defaults = spec["shaders"][shader]
    if not defaults.get("texture") or set(defaults) - {"texture", "bend", "pulseProperty", "tint"}:
        raise ValueError("Invalid particle shader profile " + shader)
    props = {k: v for group in ("m_Floats", "m_TexEnvs") for entry in material["properties"].get(group, [])
             for k, v in entry.items()}
    blend = float(props["_DstBlend"])
    if blend not in (0., 1., 10.):
        raise ValueError("Unsupported particle destination blend")
    rule = dict(shader=shader, texture=defaults["texture"], composite="additive" if blend == 1 else "alpha")
    if defaults.get("tint"):
        rule["tint"] = defaults["tint"]
    if int(props.get("_EmissionMap", {}).get("m_Texture", {}).get("fileID", 0)):
        rule["emission"] = True
    if not overlay and defaults.get("bend"):
        rule["bend"] = True
    if not overlay and defaults.get("pulseProperty"):
        rule["pulse"] = [float(props[defaults["pulseProperty"]])] * 3
    return rule


def emitter_rules(windows, materials, periods, sequences, spec):
    if set(spec) - {"shaders", "overlayShaders", "maximumBurst", "pending"}:
        raise ValueError("Unknown source particle option")
    groups = {}
    for key, window in windows.items():
        if key.casefold() in periods:
            continue
        draws = [row for row in window["renderers"] if row["enabled"]]
        active = [row for row in draws if row.get("emitter")]
        if not active:
            continue
        clocks = [float(row["particle"]["lengthInSec"]) for row in active]
        if any(not math.isfinite(n) or not .001 <= n <= 86400 for n in clocks):
            raise ValueError("Invalid source particle interval")
        group = {"materials": {}, "overlays": {}, "duration": max(clocks)}
        if key in sequences:
            group.update(duration=sequences[key]["duration"], clock=True)
        if "maximumBurst" in spec:
            group["maximumBurst"] = spec["maximumBurst"]
        owners = {}
        for row in draws:
            overlay = not row.get("emitter")
            refs = row["materials"]
            if overlay and (len(refs) != 1 or materials.get(refs[0], {}).get("shaderName")
                            not in spec.get("overlayShaders", [])):
                continue
            if not refs or not materials.get(refs[0], {}).get("name"):
                raise ValueError("Missing source particle material")
            material = materials[refs[0]]
            name = material["name"]
            if owners.setdefault(name, refs[0]) != refs[0]:
                raise ValueError("Ambiguous source particle material " + name)
            group["overlays" if overlay else "materials"][name] = _preset(material, spec, overlay)
        groups[key] = group
    return groups


def compile_emitters(project, windows, materials, sequences, groups, limits):
    from unity_window_particles import plan_particles
    if not isinstance(limits, dict) or limits.keys() - groups.keys():
        raise ValueError("Unknown deferred particle input")
    eligible, pending = groups.copy(), {}
    # Re-probe known unsupported shapes. A newly supported source joins the
    # combined budget automatically. Any other failure is a publication error.
    for key, reason in limits.items():
        try:
            plan_particles(project, windows, materials, sequences, {key: groups[key]})
        except ValueError as exc:
            if str(exc) != reason:
                raise
            pending[key] = reason
            del eligible[key]
    plan = plan_particles(project, windows, materials, sequences, eligible) if eligible else None
    return plan, {"groups": sorted(eligible), "pending": pending}


def bind_emitters(compiler, options, report):
    rules = options["scenery"]
    if "sourceParticles" not in rules:
        return
    if "particles" in rules or "windowParticles" in options:
        raise ValueError("Select a single source of particle groups")
    raw = (compiler.output / "window-sources.json").read_bytes()
    if sha256(raw).hexdigest() != report["sha256"]:
        raise ValueError("Window inventory changed during assembly")
    data, spec = json.loads(raw), rules["sourceParticles"]
    windows, materials, seq = data["windows"], data["materials"], data["timelines"]
    groups = emitter_rules(windows, materials, {k.casefold() for k in options["residentLighting"]}, seq, spec)
    plan, report["emittersByShader"] = compile_emitters(compiler.project, windows, materials, seq,
                                                       groups, spec.get("pending", {}))
    if plan:
        options["windowParticles"] = plan
