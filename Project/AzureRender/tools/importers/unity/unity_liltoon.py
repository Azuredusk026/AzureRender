"""Read lilToon ShaderLab declarations and the typed, serialized Unity material state."""
from __future__ import annotations

import math
import re

from unity_source import external, load_document, local


_DECLARATION = re.compile(r'\A(?:\s|//[^\n]*\n|/\*.*?\*/)*Shader\s*"([^"\n]+)"\s*\{', re.S)
_VARIANT = re.compile(r"(?:Hidden/)?(?:lilToon(?:Optional)?/)?lilToon"
                      r"(?:Lite|Opaque|Cutout|Transparent|OnePass|TwoPass|Outline|Only|Tessellation|"
                      r"Refraction|Blur|Fur|Gem|Multi|FakeShadow|Overlay)*", re.I)
_GROUPS = {"m_Floats": "floats", "m_Ints": "integers", "m_Colors": "colors", "m_TexEnvs": "textures"}


def _shader(project, shader):
    guid = shader.get("guid", "").lower()
    path = getattr(project, "paths", {}).get(guid)
    if local(shader) == "0" or not path or path.suffix.lower() != ".shader":
        return None
    path = project.resolve(shader)
    names = getattr(project, "_shader_declarations", None)
    if names is None:
        names = project._shader_declarations = {}
    if path not in names:
        declaration = _DECLARATION.match(project.read(path).decode("utf-8-sig", errors="replace"))
        names[path] = declaration[1] if declaration else ""
    name = names[path]
    if _VARIANT.fullmatch(name):
        return {"name": name, "source": project.relative(path), "guid": guid, "fileID": local(shader)}
    return None


def material_source(project, obj):
    """Find the declared shader and resolve Material Variant overrides from base to leaf."""
    chain, visited = [], set()
    current = obj
    while True:
        identity = (current.path, current.source_id)
        if identity in visited or len(chain) >= 64:
            raise ValueError("Cyclic or excessively deep Material Variant ancestry")
        visited.add(identity)
        chain.append(current)
        parent = current.data.get("m_Parent")
        if local(parent) == "0":
            break
        current = external(project, parent, "Material") if parent.get("guid") else (
            project.objects(current.path).get(local(parent)))
        if current is None or current.kind != "Material":
            raise ValueError("Missing Material Variant parent")
    shader = next((entry.data["m_Shader"] for entry in chain if local(entry.data.get("m_Shader")) != "0"), {})
    declaration = _shader(project, shader)
    if declaration is None:
        return None

    fields = {}
    for entry in reversed(chain):
        saved = entry.data.get("m_SavedProperties", {})
        seen = set()
        for group, category in _GROUPS.items():
            rows = saved.get(group, []) or []
            for row in [rows] if isinstance(rows, dict) else rows:
                if not isinstance(row, dict):
                    raise ValueError("Invalid saved material property in " + group)
                for key, value in row.items():
                    if key in seen:
                        raise ValueError("Duplicate saved material property " + key)
                    fields[key] = (category, value)
                    seen.add(key)
    return declaration, fields


def _number(value):
    result = float(value)
    if not math.isfinite(result):
        raise ValueError("Expected a finite number")
    return result


def _vector(value, axes, default=None):
    if not isinstance(value, dict):
        raise ValueError("Expected a vector")
    return [_number(value[k] if default is None else value.get(k, default)) for k in axes]


def _texture_encoding(project, path):
    meta = path.with_suffix(path.suffix + ".meta")
    if not meta.is_file():
        return None
    doc = load_document(project.read(meta).decode("utf-8-sig"))
    settings = doc.get("TextureImporter", {}) if isinstance(doc, dict) else None
    if not isinstance(settings, dict) or not isinstance(settings.get("mipmaps", {}), dict):
        raise ValueError("Invalid TextureImporter settings")
    sections = (settings, settings.get("mipmaps", {}))
    for name, choices in (("sRGBTexture", ("linear", "srgb")), ("linearTexture", ("srgb", "linear"))):
        flags = {str(row[name]) for row in sections if name in row}
        if flags:
            if len(flags) != 1 or not flags <= {"0", "1"}:
                raise ValueError("Invalid texture encoding " + name)
            return choices[int(flags.pop())]
    return None


def extract(project, source, add_image):
    """Keep source UVs, including unused slots. Images share indices, never transforms."""
    shader, fields = source
    record = {"schemaVersion": 1, "shader": shader, **{group: {} for group in _GROUPS.values()}}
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
                    images[identity] = add_image(ref), _texture_encoding(project, path)
                index, encoding = images[identity]
                result = {"guid": guid, "fileID": local(ref), "source": project.relative(path),
                          "index": index, "scale": _vector(value.get("m_Scale", {}), "xy", 1),
                          "offset": _vector(value.get("m_Offset", {}), "xy", 0)}
                if encoding:
                    result["colorSpace"] = encoding
            record[group][key] = result
        except (KeyError, OSError, TypeError, ValueError, OverflowError) as error:
            raise ValueError(f"Invalid lilToon {key}: {error}") from error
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
