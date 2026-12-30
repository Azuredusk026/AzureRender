"""Compile a renderer's autonomous Unity emission curve into a native toon colour track."""
from __future__ import annotations

import re

import numpy as np

from unity_animation import keys, merge_scalars
from unity_source import external, local

_EMISSION = re.compile(r"material\._EmissionColor\.([rgba])")


def resolve_clip(project, reference):
    """Only a single, continuously presented state is equivalent to a material clock."""
    if not reference.get("guid") or local(reference) == "0":
        return None
    docs = project.objects(project.resolve(reference))
    controller = docs.get(local(reference))
    if not controller or controller.kind != "AnimatorController":
        return None
    layers = controller.data.get("m_AnimatorLayers", [])
    if len(layers) != 1 or local(layers[0].get("m_Mask")) != "0":
        return None
    graph = docs[local(layers[0]["m_StateMachine"])].data
    entries = graph.get("m_ChildStates", [])
    if (len(entries) != 1 or graph.get("m_ChildStateMachines") or graph.get("m_AnyStateTransitions")
            or graph.get("m_EntryTransitions") or graph.get("m_StateMachineBehaviours")):
        return None
    state_id = local(graph["m_DefaultState"])
    if state_id != local(entries[0]["m_State"]):
        return None
    state = docs[state_id].data
    if (state.get("m_Transitions") or state.get("m_StateMachineBehaviours")
            or float(state.get("m_Speed", 1)) != 1 or float(state.get("m_CycleOffset", 0)) != 0
            or any(int(state.get(k, 0)) for k in ("m_SpeedParameterActive", "m_TimeParameterActive",
                                                  "m_CycleOffsetParameterActive"))):
        return None
    ref = state.get("m_Motion") or {}
    if not ref.get("guid") or local(ref) == "0":
        return None
    return external(project, ref, "AnimationClip")


def _color_keys(channels, stop):
    rows = merge_scalars(channels, [0., 0., 0.])
    if rows[-1][0] > stop:
        raise ValueError("Emission key after the end of the source clip")
    # Unity holds the end values outside each channel's authored interval.
    if rows[0][0] > 0:
        time, _, value, out = rows[0]
        rows[0] = time, np.zeros(3), value, out
        rows.insert(0, (0., np.zeros(3), value, np.zeros(3)))
    if rows[-1][0] < stop:
        time, incoming, value, _ = rows[-1]
        rows[-1] = time, incoming, value, np.zeros(3)
        rows.append((stop, np.zeros(3), value, np.zeros(3)))
    if not 2 <= len(rows) <= 256:
        raise ValueError("Unsupported number of emission keys")
    result = []
    for time, incoming, value, outgoing in rows:
        if not all(0 <= c <= 1 for c in value) or not all(abs(c) <= 4096 for c in (*incoming, *outgoing)):
            raise ValueError("Emission value or tangent outside the native range")
        result.append({"time": time, "value": value.tolist(),
                       "inSlope": incoming.tolist(), "outSlope": outgoing.tolist()})
    return result


def emission_track(clip, renderer_class, path=""):
    """Keep source values and Hermite slopes in the same space until fragment presentation."""
    channels = {}
    for row in clip.get("m_FloatCurves", []):
        if (row.get("path") or "") != path or str(row.get("classID")) != renderer_class:
            continue
        match = _EMISSION.fullmatch(row.get("attribute", ""))
        if not match:
            continue
        index = "rgba".index(match[1])
        if index in channels:
            raise ValueError("Duplicate renderer emission channel")
        channels[index] = keys(row["curve"], 1)
    if not channels:
        return None
    alpha = channels.pop(3, ())
    if any(v[0] != 1 or i[0] != 0 or o[0] != 0 for _, i, v, o in alpha):
        raise ValueError("An animated alpha cannot be represented by an RGB track")
    if set(channels) != {0, 1, 2}:
        raise ValueError("Expected all three emission channels")
    settings = clip["m_AnimationClipSettings"]
    stop = float(np.float32(settings["m_StopTime"]))
    loop = int(settings.get("m_LoopTime", 0))
    if (float(settings.get("m_StartTime", 0)) != 0 or float(settings.get("m_CycleOffset", 0)) != 0
            or not 0 < stop <= 86400 or loop not in (0, 1) or int(settings.get("m_HasAdditiveReferencePose", 0))):
        raise ValueError("Unsupported emission clip time range or additive pose")
    return {"colorSpace": "srgb", "interpolation": "cubicSpline",
            "loop": bool(loop), "keys": _color_keys(channels, stop)}


def apply_track(surface, track):
    """Replace the source colour only on a dedicated instance. Preserve its mask and gain."""
    extra = surface.get("extras", {})
    toon = extra.get("azureRenderMaterial", {}).get("stylizedToon")
    source = extra.get("unityLilToon")
    if not source or toon is None or "outlineTex" in toon:
        return False
    props = source["floats"]
    gain = float(props.get("_EmissionBlend", 1))
    if not props.get("_UseEmission") or gain == 0:
        return False
    alpha = source["colors"].get("_EmissionColor", [1] * 4)[3]
    if alpha != 1 or not 0 < gain <= 1:
        raise ValueError("Unsupported base emission alpha or gain")
    # The static RGB was factored into LDR and a multiplier by unity_material.
    # The animated RGB replaces both. Keeping an HDR multiplier would apply it twice.
    extensions = surface.get("extensions", {})
    if "KHR_materials_emissive_strength" in extensions:
        del extensions["KHR_materials_emissive_strength"]
        if not extensions:
            del surface["extensions"]
    surface["emissiveFactor"] = [gain] * 3
    toon["emissionColorTrack"] = track
    return True
