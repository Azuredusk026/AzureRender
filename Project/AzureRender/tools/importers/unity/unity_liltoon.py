"""Read lilToon ShaderLab declarations and the typed, serialized Unity material state."""
from __future__ import annotations

import math
import re

from unity_shaderlab import PROPERTY_GROUPS, saved_properties, texture_encoding
from unity_source import local
from unity_toon_lighting import additional_lights


_VARIANT = re.compile(r"(?:Hidden/)?(?:lilToon(?:Optional)?/)?lilToon"
                      r"(?:Lite|Opaque|Cutout|Transparent|OnePass|TwoPass|Outline|Only|Tessellation|"
                      r"Refraction|Blur|Fur|Gem|Multi|FakeShadow|Overlay)*", re.I)


def material_source(project, obj):
    return saved_properties(project, obj, _VARIANT)


def _number(value):
    result = float(value)
    if not math.isfinite(result):
        raise ValueError("Expected a finite number")
    return result


def _vector(value, axes, default=None):
    if not isinstance(value, dict):
        raise ValueError("Expected a vector")
    return [_number(value[k] if default is None else value.get(k, default)) for k in axes]


def extract(project, source, add_image):
    """Keep source UVs, including unused slots. Images share indices, never transforms."""
    shader, fields = source
    record = {"schemaVersion": 1, "shader": shader, **{group: {} for group in PROPERTY_GROUPS.values()}}
    images = {}
    for key, (group, value) in fields.items():
        try:
            if group == "floats":
                result = _number(value)
            elif group == "integers":
                result = int(str(value))
            elif group == "colors":
                result = _vector(value, "rgba")
            else:
                if not isinstance(value, dict) or not isinstance(value.get("m_Texture"), dict):
                    raise ValueError("Invalid texture environment")
                ref = value["m_Texture"]
                if local(ref) == "0":
                    continue
                guid = ref.get("guid", "").lower()
                path = project.resolve(ref)
                identity = (guid, local(ref))
                if identity not in images:
                    images[identity] = add_image(ref), texture_encoding(project, path)
                index, encoding = images[identity]
                result = {"guid": guid, "fileID": local(ref), "source": project.relative(path),
                          "index": index, "scale": _vector(value.get("m_Scale", {}), "xy", 1),
                          "offset": _vector(value.get("m_Offset", {}), "xy", 0)}
                if encoding:
                    result["colorSpace"] = encoding
            record[group][key] = result
        except (KeyError, OSError, TypeError, ValueError, OverflowError) as error:
            raise ValueError(f"Invalid lilToon {key}: {error}") from error
    lighting = additional_lights(project, shader)
    if lighting:
        record["additionalLights"] = lighting
    return record


def _linear(value):
    """Decode an inspector Color component for a linear glTF factor."""
    c = _number(value)
    if c < 0:
        raise ValueError("Negative surface color")
    if c > 1:
        return c ** 2.2
    return c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4


def surface_properties(source):
    """Project the active lilToon channels onto the standard surface without stale URP aliases."""
    shader, fields = source
    props = {k: v for k, (_, v) in fields.items()}
    variant = shader["name"].lower()
    # In lilToon the selected pass, not the cached URP inspector, defines transparency.
    for key in ("_BaseColor", "_BaseMap", "_Surface", "_AlphaClip", "_Mode", "_Blend",
                "_MaskMap", "_MetallicGlossMap", "_OcclusionMap", "_NormalMap",
                "_Ramp", "_RampTex", "_RampMap", "_ShadowColorLut"):
        props.pop(key, None)
    if "cutout" in variant:
        props["_AlphaClip"] = 1
    elif any(token in variant for token in ("transparent", "refraction", "gem")):
        props["_Surface"] = 1
    if float(props.get("_UseBumpMap", 1)) == 0:
        props.pop("_BumpMap", None)
    # Only the glTF factors are linear. Keep the source record and the
    # native toon controls in their serialized color space.
    if "_Color" in props:
        base = props["_Color"]
        props["_Color"] = {**base, **{c: _linear(base.get(c, 1)) for c in "rgb"}}
    if "_EmissionColor" in props and float(props.get("_UseEmission", 1)) != 0:
        emission = props["_EmissionColor"]
        gain = _number(emission.get("a", 1)) * _number(props.get("_EmissionBlend", 1))
        props["_EmissionColor"] = {c: _linear(emission.get(c, 0)) * gain for c in "rgb"}
    return props
