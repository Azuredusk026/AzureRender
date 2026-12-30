"""Isolate autonomous material animation to its source renderer and derived skin slots."""
from __future__ import annotations

import json
import uuid

from unity_emission_animation import apply_track, emission_track, resolve_clip
from unity_material import sidecar
from unity_source import local, write_json


def _slots(levels, node):
    return [nodes[node]["materialSlots"] for nodes in levels if node in nodes]


def _restore(levels, previous):
    for item in previous:
        for slots in _slots(levels, item["node"]):
            if slots.get(item["slot"]) == item["asset"]:
                slots[item["slot"]] = item["base"]


def _renderer_clip(compiler, key):
    owner = local(compiler.transforms[key].data["m_GameObject"])
    parts = compiler.components.get(owner, {})
    animators = parts.get("Animator", [])
    if len(animators) != 1 or not int(animators[0].data.get("m_Enabled", 1)):
        return None
    targets = [code for name, code in (("MeshRenderer", "23"), ("SkinnedMeshRenderer", "137"))
               for _ in parts.get(name, [])]
    if len(targets) != 1:
        return None
    clip = resolve_clip(compiler.project, animators[0].data.get("m_Controller") or {})
    if clip:
        try:
            curve = emission_track(clip.data, targets[0])
        except ValueError as exc:
            compiler.project.warning(clip, "material._EmissionColor", str(exc))
            return None
        if curve:
            return clip, curve
    return None


def _variant(root, material, track):
    # Material slots reference imported UUIDs, never names supplied by the clip.
    if str(uuid.UUID(material)) != material:
        raise ValueError("Expected a canonical material asset identifier")
    source = root / ("material-" + material + ".azurematerial")
    doc = json.loads(source.read_bytes())
    surface, = doc["surface"]["materials"]
    if not apply_track(surface, track):
        return None
    encoded = json.dumps(track, sort_keys=True, allow_nan=False, separators=(",", ":"))
    identity = str(uuid.uuid5(uuid.UUID(material), "unity:emission:" + encoded))
    target = root / ("material-" + identity + ".azurematerial")
    write_json(target, doc)
    sidecar(target, identity)
    return identity


def bind_tracks(compiler, bindings, levels, previous=()):
    """Rebuild level overrides from the static slots, including currently inactive models."""
    index = [{node["id"]: node for node in level["nodes"]} for level in levels]
    _restore(index, previous)
    compiler.emission_tracks = {}
    records = []
    for binding in bindings:
        key = binding.get("transform")
        if not key or binding.get("meshNode") is not None or binding.get("materialSlots") != 1:
            continue
        motion = _renderer_clip(compiler, key)
        if not motion:
            continue
        clip, track = motion
        slot = "unity-slot-0"
        targets = _slots(index, binding["node"])
        if not targets:
            continue
        sources = {slots.get(slot) for slots in targets}
        if len(sources) != 1 or None in sources:
            raise ValueError("Ambiguous single-slot animation target " + key)
        base, = sources
        variant = _variant(compiler.output, base, track)
        if not variant:
            continue
        for slots in targets:
            slots[slot] = variant
        compiler.emission_tracks[key] = track
        records.append({"node": binding["node"], "transform": key, "slot": slot,
                        "base": base, "asset": variant, "clip": compiler.project.relative(clip.path),
                        "fileID": clip.source_id, "keys": len(track["keys"]), "loop": track["loop"]})
    return records
