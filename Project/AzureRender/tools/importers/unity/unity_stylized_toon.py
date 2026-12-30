"""Project active lilToon features onto the versioned Azure stylizedToon contract."""
from __future__ import annotations


_GROUPS = {
    "Shadow": ("ShadowColor", "Shadow2ndColor", "Shadow3rdColor", "ShadowBorderColor",
               "ShadowStrength", "ShadowEnvStrength", "ShadowMainStrength", "ShadowBorderRange", "ShadowBorderMask",
               "ShadowPostAO", "BackfaceForceShadow",
               *(f"Shadow{layer}{prop}" for layer in ("", "2nd", "3rd") for prop in ("Border", "Blur", "Receive"))),
    "Rim": ("RimColor", "RimColorTex", "RimBorder", "RimBlur", "RimFresnelPower", "RimDirRange",
            "RimDirStrength", "RimIndirColor", "RimIndirRange", "RimIndirBorder", "RimIndirBlur",
            "RimEnableLighting", "RimShadowMask", "RimMainStrength", "RimBackfaceMask"),
    "RimShade": ("RimShadeColor", "RimShadeMask", "RimShadeBorder", "RimShadeBlur", "RimShadeFresnelPower"),
    "Backlight": ("BacklightColor", "BacklightColorTex", "BacklightBorder", "BacklightBlur",
                  "BacklightDirectivity", "BacklightReceiveShadow", "BacklightMainStrength",
                  "BacklightViewStrength", "BacklightNormalStrength", "BacklightBackfaceMask"),
    "MatCap": ("MatCapColor", "MatCapTex", "MatCapBlendMode", "MatCapEnableLighting", "MatCapMainStrength"),
    "Reflection": ("ReflectionColor", "ReflectionColorTex", "Smoothness", "ApplySpecular", "ApplyReflection", "SpecularToon",
                   "SpecularBorder", "SpecularBlur"),
    "Outline": ("OutlineColor", "OutlineTex", "OutlineWidth"),
}
TEXTURE_SLOTS = ("shadowBorderMask", "outlineTex", "rimShadeMask", "matcapTex", "backlightColorTex",
                 "rimColorTex", "reflectionColorTex")
_BLENDS = ("normal", "add", "screen", "multiply")


def _value(key, value):
    if key in TEXTURE_SLOTS:
        return value["index"]
    if key == "matcapBlendMode":
        if value not in range(len(_BLENDS)):
            raise ValueError("Unknown material capture blend mode")
        return _BLENDS[int(value)]
    if key in ("specularToon", "shadowPostAO", "applySpecular", "applyReflection",
               "rimBackfaceMask", "backlightBackfaceMask"):
        if value not in (0, 1):
            raise ValueError("Expected a boolean toggle")
        return bool(value)
    if key.endswith("Color"):
        maximum = 16 if key in ("rimColor", "rimIndirColor", "backlightColor", "matcapColor", "reflectionColor") else 1
        if len(value) != 4 or not 0 <= value[3] <= 1 or not all(0 <= c <= maximum for c in value[:3]):
            raise ValueError("Color outside the native range")
        return value
    if key.startswith("light"):
        limits = (0, 16)
    elif key.endswith(("Power", "Directivity")):
        limits = (.001, 128)
    elif key.endswith("DirRange") or key == "rimIndirRange":
        limits = (-.999, 1)
    elif key == "outlineWidth":
        limits = (0, 8)
    else:
        limits = (0, 1)
    if not limits[0] <= value <= limits[1]:
        raise ValueError("Outside the native control range")
    return value


def _mask_transform(colors, native):
    if "_ShadowAOShift" not in colors and "_ShadowAOShift2" not in colors:
        return
    x, y, z, w = colors.get("_ShadowAOShift", [1, 0, 1, 0])
    a, b = colors.get("_ShadowAOShift2", [1, 0])[:2]
    if max(map(abs, (x, y, z, w, a, b))) > 4096:
        raise ValueError("_ShadowAOShift exceeds the native range")
    native.update(shadowMaskScale=[x, z, a], shadowMaskBias=[y, w, b])


def _active(source):
    fields = {**source["floats"], **source["integers"], **source["colors"], **source["textures"]}
    native = {"schemaVersion": 1}
    if "additionalLights" in source:
        native["receiveLocalShadows"] = source["additionalLights"]["receiveLocalShadows"]
    keys = ["AsUnlit", "LightMinLimit", "LightMaxLimit", "AAStrength"]
    for group, names in _GROUPS.items():
        enabled = fields.get("_Use" + group)
        if enabled is None:
            enabled = ((group == "Outline" and "outline" in source["shader"]["name"].lower()) or
                       (group == "Shadow" and "_ShadowColor" in fields))
        if enabled not in (0, 1):
            raise ValueError("Invalid feature switch _Use" + group)
        if group == "Outline" and not fields.get("_OutlineWidth"):
            continue
        if enabled:
            keys.extend(names)
            if group == "Shadow":
                _mask_transform(source["colors"], native)
            elif group == "MatCap":
                # An enabled, unassigned MatCap still uses ShaderLab's white texture.
                native["matcapEnabled"] = True
        elif group == "Shadow":
            native["shadowStrength"] = 0
    bound = set()
    for name in keys:
        prop = "_" + name
        if prop not in fields:
            continue
        key = "aaStrength" if name == "AAStrength" else name[0].lower() + name[1:]
        key = key.replace("matCap", "matcap")
        try:
            native[key] = _value(key, fields[prop])
            if key in TEXTURE_SLOTS and "colorSpace" in fields[prop]:
                native.setdefault("textureColorSpaces", {})[key] = fields[prop]["colorSpace"]
        except (ValueError, TypeError) as error:
            raise ValueError(f"{prop}: {error}") from error
        bound.add(prop)
    if native.get("lightMinLimit", 0) > native.get("lightMaxLimit", 1):
        raise ValueError("Inverted _LightMinLimit and _LightMaxLimit")
    return native, bound


def bind(material, audit):
    extra = material["extras"]
    source, profile = extra["unityLilToon"], extra["azureRenderMaterial"]
    if material["alphaMode"] == "BLEND" or "surface" in profile:
        audit["surfaceFallback"] = "blend"
        return
    try:
        native, bound = _active(source)
    except ValueError as error:
        # Keep the complete source and surface. Never clip an HDR material to a different colour.
        audit["surfaceFallback"] = str(error)
        return
    emitting = "emissiveTexture" in material or any(material.get("emissiveFactor", []))
    if emitting and "outlineTex" in native:
        audit["surfaceFallback"] = "emission conflicts with outlineTex"
        return
    if "azureLightmap" in extra and "rimShadeMask" in native:
        audit["surfaceFallback"] = "lightmap conflicts with rimShadeMask"
        return
    profile["stylizedToon"] = native
    if "emissiveTexture" in material:
        bound.add("_EmissionMap")
    audit["nativeFields"] = sorted(native.keys() - {"schemaVersion"})
    base = material["pbrMetallicRoughness"].get("baseColorTexture")
    if base:
        bound.update(k for k in ("_MainTex", "_BaseMap", "_BaseColorMap")
                     if source["textures"].get(k, {}).get("index") == base["index"])
    if "normalTexture" in material:
        bound.add("_BumpMap")
    audit["unboundTextures"] = sorted(source["textures"].keys() - bound)


def for_lightmap(material):
    """Only a rim-shade texture competes with the mesh's UV1 lightmap."""
    profile = material.get("extras", {}).get("azureRenderMaterial", {})
    if "rimShadeMask" not in profile.get("stylizedToon", {}):
        return False
    del profile["stylizedToon"]
    return True


def remap(native, indices):
    for key in TEXTURE_SLOTS:
        if key in native:
            native[key] = indices[native[key]]


def baked_identity(identity):
    import uuid
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:lightmap-material:" + str(uuid.UUID(identity))))


def bind_baked(assets, overrides, slots):
    """Keep the source override editable when the same material also has unbaked draws."""
    import json
    from unity_source import write_json
    for slot in sorted(slots):
        if slot not in overrides:
            continue
        identity = overrides[slot]
        variant = baked_identity(identity)
        source = assets / f"material-{identity}.azurematerial"
        if source.resolve().parent != assets.resolve():
            raise ValueError("Invalid lightmap material source")
        document = json.loads(source.read_bytes())
        surface, = document["surface"]["materials"]
        if not for_lightmap(surface):
            continue
        target = assets / f"material-{variant}.azurematerial"
        meta = target.with_suffix(".azurematerial.azmeta")
        if (target.is_symlink() or meta.is_symlink() or target.exists() != meta.exists()
                or (meta.exists() and json.loads(meta.read_bytes()).get("id") != variant)):
            raise ValueError("Lightmap material identity conflict")
        if not target.exists() or json.loads(target.read_bytes()) != document:
            write_json(target, document)
        if not meta.exists():
            write_json(meta, {"schemaVersion": 1, "id": variant, "settings": {}})
        overrides[slot] = variant
