"""Resolve ShaderLab declarations, Material Variant properties and image encodings."""
import re

from unity_source import external, load_document, local


_DECLARATION = re.compile(r'\A(?:\s|//[^\n]*\n|/\*.*?\*/)*Shader\s*"([^"\n]+)"\s*\{', re.S)
PROPERTY_GROUPS = {"m_Floats": "floats", "m_Ints": "integers", "m_Colors": "colors", "m_TexEnvs": "textures"}


def _shader(project, shader, pattern):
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
    if pattern.fullmatch(name):
        return {"name": name, "source": project.relative(path), "guid": guid, "fileID": local(shader)}
    return None


def saved_properties(project, obj, pattern, *, groups=PROPERTY_GROUPS):
    """Resolve the requested property tables from base material to leaf variant."""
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
    declaration = _shader(project, shader, pattern)
    if declaration is None:
        return None

    fields = {}
    for entry in reversed(chain):
        saved = entry.data.get("m_SavedProperties", {})
        seen = set()
        for group in groups:
            category = PROPERTY_GROUPS[group]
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


def texture_settings(project, path):
    meta = path.with_suffix(path.suffix + ".meta")
    if not meta.is_file():
        return {}
    doc = load_document(project.read(meta).decode("utf-8-sig"))
    settings = doc.get("TextureImporter", {}) if isinstance(doc, dict) else None
    if not isinstance(settings, dict) or not isinstance(settings.get("mipmaps", {}), dict):
        raise ValueError("Invalid TextureImporter settings")
    return settings


def texture_encoding(project, path, settings=None):
    if settings is None:
        settings = texture_settings(project, path)
    sections = (settings, settings.get("mipmaps", {}))
    for name, choices in (("sRGBTexture", ("linear", "srgb")), ("linearTexture", ("srgb", "linear"))):
        flags = {str(row[name]) for row in sections if name in row}
        if flags:
            if len(flags) != 1 or not flags <= {"0", "1"}:
                raise ValueError("Invalid texture encoding " + name)
            return choices[int(flags.pop())]
    return None
