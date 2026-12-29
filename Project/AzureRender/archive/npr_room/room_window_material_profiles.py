"""Map source window surface inputs to compatible native Room material profiles."""

from math import isfinite


def source_texture(properties):
    maps = properties.get("m_TexEnvs", {})
    for name in ("_BaseMap", "_MainTex"):
        row = maps.get(name)
        if row and row["m_Texture"].get("fileID") and row["m_Texture"].get("guid"):
            return name, row
    return None, None


def surface_color(colors):
    value = colors.get("_BaseColor", colors.get("_Color"))
    if "_TopColor" in colors and "_BottomColor" in colors:
        a, b = colors["_TopColor"], colors["_BottomColor"]
        values = [(float(a[channel]) + float(b[channel])) / 2 for channel in "rgb"]
        if not all(isfinite(component) and component >= 0 for component in values):
            raise ValueError("Expected finite nonnegative source color stops")
        return [min(1, component) for component in values] + [1], "source-color-stop-midpoint"
    if value is None:
        return [1, 1, 1, 1], "unit-default"
    rgba = [float(value[channel]) for channel in "rgba"]
    if not all(isfinite(component) and 0 <= component <= 1 for component in rgba):
        raise ValueError("Expected normalized source window color")
    return rgba, "source-base-color"


def texture_layers(tint, transform, composite):
    scale, offset = transform["m_Scale"], transform["m_Offset"]
    return {
        "schemaVersion": 2, "lighting": "unlit",
        "layers": [{"role": "base", "texture": 0, "sampleMode": "rgba", "uv": {
            "set": 0, "scaleOffset": [scale["x"], scale["y"], offset["x"], 1 - scale["y"] - offset["y"]],
            "rotation": [1, 0, 0, 1], "speed": [0, 0]}}],
        "tint": tint, "blendTint": [0, 0, 0, 0], "clock": {"rate": 0, "offsetSeconds": 0},
        "softIntersection": {"enabled": False, "distance": 1, "bias": 0},
        "highlightExpansion": {"threshold": 1, "gain": 0}, "postExposureWeight": 0, "globalColorWeight": 0,
        "composite": composite, "depthCompare": "less-or-equal"
    }


def window_material(material, asset_uuid):
    properties = material["properties"]
    floats = properties.get("m_Floats", {})
    tint, color_source = surface_color(properties.get("m_Colors", {}))
    name, texture = source_texture(properties)
    if (texture is None) != (asset_uuid is None):
        raise ValueError("A native window texture ID must match the original binding")
    surface = {"schemaVersion": 1, "lighting": "unlit"}
    features = ["unlit-surface"]
    pbr = {"baseColorFactor": tint, "metallicFactor": 0, "roughnessFactor": 1}
    mode = "OPAQUE"
    if floats.get("_AlphaClip"):
        mode = "MASK"
    elif floats.get("_Surface") == 1 or floats.get("_DstBlend", 0):
        mode = "BLEND"
    additive = floats.get("_Blend") == 2 and (floats.get("_SrcBlend"), floats.get("_DstBlend")) == (5, 1)
    has_uv_transform = texture and (texture["m_Scale"] != {"x": 1, "y": 1}
                                    or texture["m_Offset"] != {"x": 0, "y": 0})
    if additive or has_uv_transform:
        if texture is None or mode != "BLEND":
            raise ValueError("The layered window pass needs a transparent source texture")
        features.append("unlit-texture-layers")
        surface = texture_layers(tint, texture, "additive" if additive else "alpha")
        pbr["baseColorFactor"] = [1, 1, 1, 1]
    profile = {"class": "generic", "features": features, "schemaVersion": 2, "surface": surface}
    output = {"alphaMode": mode, "doubleSided": floats.get("_Cull", 2) == 0,
              "extras": {"azureRenderMaterial": profile}, "pbrMetallicRoughness": pbr}
    if mode == "MASK":
        output["alphaCutoff"] = floats.get("_Cutoff", .5)
    binding = {}
    assets = []
    if asset_uuid:
        pbr["baseColorTexture"] = {"index": 0}
        binding["0"] = {"asset": asset_uuid, "usage": "albedo"}
        assets.append({"source": 0})
    document = {"schemaVersion": 3, "typeId": "azure.profile", "parameters": {}, "textures": binding,
                "surface": {"asset": {"version": "2.0"}, "materials": [output], "textures": assets}}
    return document, {
        "sourceTextureSlot": name, "nativeAlphaMode": mode, "nativeComposition": surface.get("composite", "standard"),
        "nativeColorSource": color_source
    }
