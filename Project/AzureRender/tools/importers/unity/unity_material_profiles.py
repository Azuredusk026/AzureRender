"""Validated, identity-based Unity material rules. No asset paths or expressions."""
import json
import re
import struct
from copy import deepcopy
from pathlib import Path


_CLASSES = ("generic", "skin", "face", "hair", "fabric", "metal")
_TEXTURES = {"_BaseMap", "_BumpMap", "_Ramp", "_ShadowColorLut", "_MaskMap",
             "_MetallicGlossMap", "_OcclusionMap", "_EmissionMap"}
_COLORS = {"_BaseColor", "_EmissionColor"}
_MODES = {"_Surface": 1, "_AlphaClip": 1, "_Mode": 3, "_Blend": 3, "_Cull": 2,
          "_UseEmission": 1, "_UseReflection": 1}
_SCALARS = {"_Cutoff", "_BumpScale", "_Metallic", "_Smoothness", "_GlossMapScale", "_OcclusionStrength", *_MODES}
_SYNONYMS = {"_MainTex": "_BaseMap", "_NormalMap": "_BumpMap", "_Color": "_BaseColor",
             "_RampMap": "_Ramp", "_RampTex": "_Ramp", "_AlphaCutoff": "_Cutoff",
             "_Glossiness": "_Smoothness"}
_TARGETS = _TEXTURES | _COLORS | _SCALARS


def _unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate material profile key: {key}")
        result[key] = value
    return result


def _fields(value, name, required, optional=()):
    if not isinstance(value, dict):
        raise ValueError(f"{name} requires an object")
    missing = set(required) - value.keys()
    extra = value.keys() - set(required) - set(optional)
    if missing or extra:
        raise ValueError(f"{name}: missing {sorted(missing)}, unknown {sorted(extra)}")


def _identity(ref):
    guid, file_id = ref.get("guid"), ref.get("fileID")
    if not isinstance(guid, str) or not re.fullmatch("[a-fA-F0-9]{32}", guid) or guid == "0"*32:
        raise ValueError("Expected a nonzero Unity GUID")
    if not re.fullmatch(r"-?[1-9][0-9]{0,18}", str(file_id)) or not -(2**63) <= int(file_id) < 2**63:
        raise ValueError("Expected a nonzero signed 64-bit Unity fileID")
    return guid.lower(), str(file_id)


def _number(value, field, low, high):
    if type(value) not in (float, int) or not low <= value <= high:
        raise ValueError(f"{field} outside [{low}, {high}]")
    # The native loader also checks open bounds after narrowing to float.
    return struct.unpack("<f", struct.pack("<f", value))[0]


def _vector(value, field, low, limits):
    if not isinstance(value, list) or len(value) != len(limits):
        raise ValueError(f"{field} requires {len(limits)} numbers")
    for item, high in zip(value, limits):
        _number(item, field, low, high)


def _profile(rule):
    category = rule["class"]
    if category not in _CLASSES:
        raise ValueError(f"Unsupported material class: {category}")
    features = ["neutral-fallback" if category == "generic" else "stylized-shadow"]
    if category == "hair":
        features.append("hair-anisotropy")
    profile = {"schemaVersion": 2, "class": category, "features": features}
    if "styleParameters" in rule:
        _vector(rule["styleParameters"], "styleParameters", 0, (1, 1, 4, 4))
        profile["styleParameters"] = rule["styleParameters"]
    if "radianceScale" in rule:
        _number(rule["radianceScale"], "radianceScale", 0, 16)
        profile["radianceScale"] = rule["radianceScale"]
    for key, classes, edge, factor, limit in (
        ("angelRing", ("hair",), "elevation", "anisotropy", 4),
        ("softShadow", ("skin", "face", "fabric"), "threshold", "occlusion", 1),
    ):
        if key not in rule:
            continue
        if category not in classes:
            raise ValueError(f"{key} cannot be applied to {category}")
        detail = rule[key]
        _fields(detail, key, ("strength", "width", edge, factor, "color"))
        _number(detail["strength"], key + ".strength", 0, limit)
        _number(detail["width"], key + ".width", .01, 1)
        _number(detail[edge], key + "." + edge, -1, 1)
        _number(detail[factor], key + "." + factor, 0, 1)
        _vector(detail["color"], key + ".color", 0, (limit,) * 3)
        profile[key] = {"schemaVersion": 1, **detail}
    if "hair" in rule:
        if category != "hair":
            raise ValueError("hair parameters require class hair")
        hair = rule["hair"]
        _fields(hair, "hair", ("power", "strength", "rampRow", "strandShift"), ("cameraOffset", "upperLimit"))
        _number(hair["power"], "hair.power", 1, 2048)
        _number(hair["strength"], "hair.strength", 0, 4)
        _number(hair["rampRow"], "hair.rampRow", 0, 9)
        if type(hair["rampRow"]) is not int:
            raise ValueError("hair.rampRow requires an integer")
        _number(hair["strandShift"], "hair.strandShift", -1, 1)
        if "cameraOffset" in hair:
            _vector(hair["cameraOffset"], "hair.cameraOffset", -16, (16,)*3)
        if "upperLimit" in hair:
            if _number(hair["upperLimit"], "hair.upperLimit", 0, 16) <= 0:
                raise ValueError("hair.upperLimit must be positive")
        profile["hair"] = hair
    if "rim" in rule:
        if category == "hair":
            raise ValueError("Hair rim uses styleParameters[3], not colorAdjustment.rim")
        rim = rule["rim"]
        _fields(rim, "rim", ("color", "intensity", "width"))
        _vector(rim["color"], "rim.color", 0, (16,)*3)
        _number(rim["intensity"], "rim.intensity", 0, 16)
        if _number(rim["width"], "rim.width", 0, 1) >= 1:
            raise ValueError("rim.width must be less than one")
        profile["colorAdjustment"] = {"schemaVersion": 1, "rim": rim}
    return profile


def load_profiles(path):
    """Read a version-one JSON manifest, indexed by (kind, GUID, fileID)."""
    data = json.loads(Path(path).read_text(encoding="utf-8-sig"), object_pairs_hook=_unique)
    _fields(data, "material profiles", ("schemaVersion", "rules"))
    if type(data["schemaVersion"]) is not int or data["schemaVersion"] != 1 or not isinstance(data["rules"], list):
        raise ValueError("Expected material profile schemaVersion 1 and a rules array")
    profiles = {}
    for index, rule in enumerate(data["rules"]):
        try:
            _fields(rule, "rule", ("class",),
                    ("shader", "material", "aliases", "styleParameters", "radianceScale", "emissionScale",
                     "baseColorTint", "hair", "rim", "angelRing", "softShadow"))
            if ("shader" in rule) == ("material" in rule):
                raise ValueError("Specify exactly one shader or material identity")
            kind = "material" if "material" in rule else "shader"
            _fields(rule[kind], kind, ("guid", "fileID"))
            key = (kind, *_identity(rule[kind]))
            if key in profiles:
                raise ValueError(f"Duplicate material profile identity: {key}")
            aliases = rule.get("aliases", {})
            if not isinstance(aliases, dict):
                raise ValueError("aliases requires a property map")
            targets = set()
            for source, target in aliases.items():
                if (not re.fullmatch("[a-zA-Z_][a-zA-Z0-9_]*", source)
                        or source in _TARGETS or source in _SYNONYMS):
                    raise ValueError(f"Expected a custom property identifier: {source}")
                if not isinstance(target, str) or target not in _TARGETS:
                    raise ValueError(f"Unknown property target for {source}: {target}")
                if target in targets:
                    raise ValueError(f"Duplicate property target: {target}")
                targets.add(target)
            adjustments = {}
            if "emissionScale" in rule:
                _number(rule["emissionScale"], "emissionScale", 0, 16)
                adjustments["emissionScale"] = rule["emissionScale"]
            if "baseColorTint" in rule:
                _vector(rule["baseColorTint"], "baseColorTint", 0, (1, 1, 1))
                adjustments["baseColorTint"] = rule["baseColorTint"]
            profiles[key] = (_profile(rule), aliases, adjustments)
        except ValueError as error:
            raise ValueError(f"Material profiles rules[{index}]: {error}") from error
    return profiles


def match_profile(profiles, material, shader):
    """Select one complete rule. A compiled material owns its texture bindings."""
    for kind, ref in (("material", material), ("shader", shader)):
        if not ref or "guid" not in ref or str(ref.get("fileID", 0)) == "0":
            continue
        guid, file_id = _identity(ref)
        entry = profiles.get((kind, guid, file_id))
        if entry is not None:
            profile, aliases, adjustments = entry
            trace = {"matchedBy": kind, "guid": guid, "fileID": file_id,
                     "class": profile["class"], "aliases": aliases.copy()}
            trace.update(deepcopy(adjustments))
            return deepcopy(profile), trace
    return None, None


def _validate_property(group, name, target, value):
    if target in _TEXTURES:
        if group != "m_TexEnvs" or not isinstance(value, dict):
            raise ValueError(f"{name} requires a texture property")
        ref = value.get("m_Texture")
        _fields(ref, f"{name}.m_Texture", ("fileID",), ("guid", "type"))
        if str(ref["fileID"]) != "0":
            _identity(ref)
    elif target in _COLORS:
        if group != "m_Colors" or not isinstance(value, dict) or not {"r", "g", "b"} <= value.keys():
            raise ValueError(f"{name} requires a color property")
        for channel in "rgba":
            limit = 1 if target == "_BaseColor" or channel == "a" else 65504
            _number(float(value.get(channel, 1)), name, 0, limit)
    elif target in _SCALARS:
        if group not in ("m_Floats", "m_Ints"):
            raise ValueError(f"{name} requires a scalar property")
        number = float(value)
        if target in _MODES:
            if number not in range(_MODES[target] + 1):
                raise ValueError(f"Invalid {name} mode")
        elif target == "_BumpScale":
            _number(number, name, -8, 8)
        else:
            _number(number, name, 0, 1)


def mapped_properties(saved, aliases):
    """Resolve aliases without changing the source object or masking other properties."""
    props, sources = {}, {}
    for group in ("m_TexEnvs", "m_Floats", "m_Ints", "m_Colors"):
        for item in saved.get(group, []):
            if not isinstance(item, dict):
                raise ValueError(f"Invalid Unity property in {group}")
            for name, value in item.items():
                target = aliases.get(name, name)
                canonical = _SYNONYMS.get(target, target)
                if target in props:
                    raise ValueError(f"Conflicting Unity property {name} for {canonical}")
                try:
                    _validate_property(group, name, canonical, value)
                except (ValueError, TypeError, OverflowError) as error:
                    raise ValueError(f"Invalid {group}.{name}: {error}") from error
                props[target] = value
                if target != name:
                    sources[target] = name
    for name, canonical in _SYNONYMS.items():
        if name in props and canonical in sources:
            raise ValueError(f"Conflicting Unity properties {name} and {sources[canonical]}")
    return props, sources
