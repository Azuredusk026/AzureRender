"""Translate transparent stencil writers and additive overlays to the native material pass."""
import re


def _integer(key, value, minimum, maximum):
    number = float(value)
    if not number.is_integer() or not minimum <= number <= maximum:
        raise ValueError(f"Invalid {key} value for material stencil")
    return int(number)


def _queue(project, data):
    custom = _integer("m_CustomRenderQueue", data.get("m_CustomRenderQueue", -1), -1, 5000)
    if custom >= 0:
        return custom
    shader = data.get("m_Shader", {})
    if shader.get("guid", "").lower() in project.paths:
        path = project.resolve(shader)
        if path.suffix.lower() == ".shader":
            source = project.read(path).decode("utf-8-sig", errors="replace")
            # Preserve quoted strings, including URLs, while skipping disabled tags.
            source = re.sub(r'("(?:\\.|[^"\\])*")|//[^\n]*|/\*.*?\*/', r'\1 ', source, flags=re.DOTALL)
            queues = {"Background": 1000, "Geometry": 2000, "AlphaTest": 2450, "Transparent": 3000, "Overlay": 4000}
            match = re.search(r'\bTags\s*\{[^{}]*?"Queue"\s*=\s*"(\w+)([+-]\d+)?"', source)
            if match and match[1] in queues:
                return _integer("Queue", queues[match[1]] + int(match[2] or 0), 0, 5000)
    return 3000


def bind_stencil(project, data, props, mapped, material, white_texture):
    if "_StencilRef" not in props or material["alphaMode"] == "MASK":
        return
    if float(props.get("_ColorMask", 15)) != 15 or float(props.get("_BlendOp", 0)) != 0:
        return
    compare = float(props.get("_StencilComp", 0))
    action = float(props.get("_StencilPass", 0))
    src, dst = float(props.get("_SrcBlend", 1)), float(props.get("_DstBlend", 0))
    depth = {0: "always", 2: "less", 4: "less-or-equal", 8: "always"}.get(float(props.get("_ZTest", 4)))
    writer = (material["alphaMode"] == "BLEND" and compare == 8 and action == 2 and
              src in (1, 5) and dst == 10)
    additive = (compare == 3 and action == 0 and src == dst == 1 and float(props.get("_AsUnlit", 0)) == 1
                and float(props.get("_ZWrite", 1)) == 0)
    if not depth or not (writer or additive) or any(float(props.get(k, 0)) for k in ("_StencilFail", "_StencilZFail")):
        return

    def field(key, fallback, maximum=255):
        return _integer(key, props.get(key, fallback), 0, maximum)

    profile = material["extras"]["azureRenderMaterial"]
    if additive:
        pbr = material["pbrMetallicRoughness"]
        # A layered unlit surface owns the color and may only use the base texture.
        if (profile.keys() - {"schemaVersion", "class"} or "metallicRoughnessTexture" in pbr or
                any(k in material for k in ("normalTexture", "occlusionTexture", "emissiveTexture", "extensions"))
                or any(material.get("emissiveFactor", []))):
            return
        tint = pbr["baseColorFactor"]
        texture = pbr["baseColorTexture"]["index"] if "baseColorTexture" in pbr else white_texture()
        pbr["baseColorFactor"] = [1, 1, 1, 1]
        material["alphaMode"] = "BLEND"
        profile["features"] = ["unlit-surface", "unlit-texture-layers"]
        profile["surface"] = {
            "schemaVersion": 2, "lighting": "unlit", "composite": "additive",
            "layers": [{"role": "base", "texture": texture, "sampleMode": "rgba",
                        "uv": {"set": 0, "scaleOffset": [1, 1, 0, 0], "rotation": [1, 0, 0, 1], "speed": [0, 0]}}],
            "tint": tint, "blendTint": [1, 1, 1, 1], "clock": {"rate": 1, "offsetSeconds": 0},
            "softIntersection": {"enabled": False, "distance": 1, "bias": 0},
            "highlightExpansion": {"threshold": 1, "gain": 0}, "postExposureWeight": 1, "globalColorWeight": 1}
        mapped["_AsUnlit"] = "surface"
        for key in ("_Color", "_BaseColor"):
            if key in mapped:
                mapped[key] = "surface.tint"
    profile["materialStencil"] = {
        "schemaVersion": 1, "reference": field("_StencilRef", 0), "readMask": field("_StencilReadMask", 255),
        "writeMask": field("_StencilWriteMask", 255), "queue": _queue(project, data),
        "compare": "always" if writer else "equal", "pass": "replace" if writer else "keep",
        "fail": "keep", "depthFail": "keep", "depthCompare": depth, "depthWrite": bool(field("_ZWrite", 0, 1))}
    for key in ("_StencilRef", "_StencilReadMask", "_StencilWriteMask", "_StencilComp", "_StencilPass",
                "_StencilFail", "_StencilZFail", "_ZTest", "_ZWrite", "_SrcBlend", "_DstBlend", "_BlendOp", "_ColorMask"):
        if key in props:
            mapped[key] = "materialStencil"
