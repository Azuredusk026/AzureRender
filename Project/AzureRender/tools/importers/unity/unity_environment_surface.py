"""Bind verified environment programs to the source material, independent of project profiles."""
import re

from unity_environment_program import bundle_source, resolve
from unity_shaderlab import saved_properties
from unity_source import local


_GRAPH = re.compile(r"(?:RecoveryFallback/)?Shader Graphs/.+")


def _unit(value, key):
    try:
        result = float(value)
    except (TypeError, ValueError):
        raise ValueError("Invalid shader value " + key) from None
    if not 0 <= result <= 1:
        raise ValueError("Expected " + key + " in [0, 1]")
    return result


def _source(project, obj):
    if not bundle_source(project) or obj.data.get("m_ValidKeywords") or obj.data.get("m_ShaderKeywords"):
        return None
    entry = saved_properties(project, obj, _GRAPH)
    if not entry:
        return None
    shader, fields = entry
    if not ({"_SunlightScaler", "_SunColorMultiply"} & fields.keys()):
        return None
    program = resolve(project, shader["name"])
    if not program:
        return None
    params = program["parameters"]
    controls = {"baseColor", "normalizeLight", "ditherFade", "lightMix"} & params.keys()
    if any(params[key] not in fields for key in controls):
        return None
    return shader, fields, program


def surface(project, obj, add_image, report):
    source = _source(project, obj)
    if not source:
        return None
    shader, fields, program = source
    params = program["parameters"]
    props = {k: v for k, (_, v) in fields.items()}
    if float(props.get("_Cull", 2)) not in (0, 2):
        return None
    mapped = {"_Cull": "doubleSided"} if "_Cull" in props else {}
    settings = {"schemaVersion": 1}
    for key in ("normalizeLight", "lightMix", "ditherFade"):
        if key in params:
            name = params[key]
            settings[key] = _unit(props[name], name)
            mapped[name] = "environmentUnlit." + key
    for key in ("vertexColor", "baseIntensity"):
        if key in params:
            settings[key] = params[key]

    factor = [1, 1, 1, 1]
    if "baseColor" in params:
        name = params["baseColor"]
        color = props[name]
        # The shader consumes the vector's RGB lanes. Coverage comes solely from the texture.
        factor[:3] = [_unit(color.get(axis), name + "." + axis) for axis in "rgb"]
        mapped[name] = "baseColorFactor.rgb"
    profile = {"schemaVersion": 2, "class": "environment", "environmentUnlit": settings}
    pbr = {"baseColorFactor": factor, "metallicFactor": 0, "roughnessFactor": 1}
    mat = {"name": obj.data.get("m_Name", "Material"), "pbrMetallicRoughness": pbr,
           "extras": {"azureRenderMaterial": profile}, "alphaMode": "MASK", "doubleSided": float(props.get("_Cull", 2)) == 0}
    if "cutoff" in params:
        mat["alphaCutoff"] = params["cutoff"]
    transforms = {}
    for name, target in (("_MainTex", "baseColorTexture"), (params.get("emission"), "emissiveTexture")):
        if name not in fields:
            continue
        ref = props[name].get("m_Texture")
        if local(ref) == "0":
            mapped[name] = "unassigned"
            continue
        container = pbr if target == "baseColorTexture" else mat
        container[target] = {"index": add_image(ref)}
        # Direct TEXCOORD0 samples ignore dormant material scale and offset.
        transforms[target] = [1, 1, 0, 0]
        if target == "emissiveTexture":
            mat["emissiveFactor"] = [1, 1, 1]
        mapped[name] = target
    retained = {k: props[k] for k in sorted(props.keys() - mapped.keys())}
    if retained:
        mat["extras"]["unityImportProperties"] = retained
        mapped.update(dict.fromkeys(retained, "unity-property-preserved"))
    invalid = obj.data.get("m_InvalidKeywords") or []
    report.append({"source": project.relative(obj.path), "fileID": obj.source_id, "properties": len(fields),
                   "mappedCount": len(mapped), "mapped": mapped, "unsupported": {}, "preservedCount": len(retained),
                   "scaleOffset": transforms, "keywords": [],
                   "invalidKeywords": sorted(set(invalid.split() if isinstance(invalid, str) else invalid)),
                   "profile": {"matchedBy": "shaderProgram", "shader": shader, "program": program,
                               "class": "environment"}})
    return mat
