"""Convert captured constant additive Room materials."""

from tools.npr_room.room_window_material_profiles import surface_color, texture_layers


def constant_additive_material(source, white_texture_id):
    floats = {row["name"]: row["value"] for row in source["floats"]}
    required = {"_AsUnlit": 1, "_SrcBlend": 1, "_DstBlend": 1, "_ZWrite": 0, "_Cull": 0}
    if any(floats.get(key) != value for key, value in required.items()):
        raise ValueError("Expected a double-sided unlit One, One surface without depth writes")
    if any(floats.get(key, 0) for key in ("_UseMain2ndTex", "_UseMain3rdTex", "_UseReflection", "_UseEmission")):
        raise ValueError("Constant additive surfaces cannot use auxiliary shading inputs")
    if not white_texture_id or any(row["texture"] for row in source["textures"]
                                   if row["name"] in ("_MainTex", "_BaseMap")):
        raise ValueError("Constant additive surfaces use only the native unit white texture")
    colors = {row["name"]: row["value"] for row in source["colors"]}
    if "_BaseColor" not in colors and "_Color" not in colors:
        raise ValueError("Constant additive surfaces need a captured base color")
    tint, _ = surface_color(colors)
    if tint[3] != 1:
        raise ValueError("The native additive pass requires unit source alpha for One, One blending")
    uv = {"m_Scale": {"x": 1, "y": 1}, "m_Offset": {"x": 0, "y": 0}}
    surface = texture_layers(tint, uv, "additive")
    # Keep the native depth test so room geometry can occlude the reflection.
    native = {
        "alphaMode": "BLEND", "doubleSided": True,
        "extras": {"azureRenderMaterial": {
            "class": "generic", "schemaVersion": 2,
            "features": ["unlit-surface", "unlit-texture-layers"], "surface": surface}},
        "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "baseColorTexture": {"index": 0},
                                 "metallicFactor": 0, "roughnessFactor": 1},
    }
    return {
        "schemaVersion": 3, "typeId": "azure.profile", "parameters": {},
        "textures": {"0": {"asset": white_texture_id, "usage": "albedo"}},
        "surface": {"asset": {"version": "2.0"}, "materials": [native], "textures": [{"source": 0}]},
    }
