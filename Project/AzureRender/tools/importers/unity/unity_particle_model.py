"""Build compact, textured glTF rigid pools and normalized clock graphs."""

from base64 import b64encode
from hashlib import sha256
from math import cos, isfinite, sin
import numpy as np

from unity_mesh import Model, builtin_mesh, decode_mesh
from unity_particle_atlas import layout, tiles
from unity_particle_motion import displacement_clip
from unity_particle_modules import _axis_sizes, _roll, _symmetric_tilt
from unity_window_surfaces import _number, _property, _vector


def _texture(project, source, rule, *, mesh=False):
    entries = source["properties"].get("m_TexEnvs", [])
    absent = mesh and not any(rule["texture"] in row for row in entries) and not any(
        int(prop.get("m_Texture", {}).get("fileID", 0)) or prop.get("m_Texture", {}).get("guid")
        for row in entries for prop in row.values())
    if absent:
        return _neutral_texel()
    texture = _property(source, "m_TexEnvs", rule["texture"]).get("m_Texture", {})
    if (texture.get("guid"), str(texture.get("fileID"))) == ("0000000000000000f000000000000000", "10300"):
        return _neutral_texel()
    path = project.resolve(texture)
    data = project.read(path)
    if path.suffix.lower() != ".png" or not data.startswith(b"\x89PNG\r\n\x1a\n") or len(data) > 16 << 20:
        raise ValueError("Expected a bounded local particle PNG")
    return {"uri": "data:image/png;base64," + b64encode(data).decode("ascii")}


def _neutral_texel():
    # The layered vertex-color path needs a multiplicative identity.
    from PIL import Image
    from unity_material import image_bytes
    pixel = image_bytes(Image.new("RGBA", (1, 1), (255, 255, 255, 255)))
    return {"uri": "data:image/png;base64," + b64encode(pixel).decode("ascii")}


def _material(source, rule, rect):
    opacity = _number(rule.get("opacity", 1), 0, 1)
    factor = _number(rule.get("intensity", 1), 0, 64)
    color = _vector(source, rule.get("tint", "_BaseColor"), "rgba", 0, 64)
    tint = [factor * c for c in color[:3]] + [opacity * color[3]]
    if rule.get("emission"):
        emission = _vector(source, "_EmissionColor", "rgb", 0, 64)
        tint[:3] = [x + y for x, y in zip(tint, emission)]
    uv = {"set": 0, "scaleOffset": rect, "rotation": [1, 0, 0, 1], "speed": [0, 0]}
    layer = {"role": "base", "texture": 0, "sampleMode": "rgba", "uv": uv}
    surface = {"schemaVersion": 2, "lighting": "unlit", "layers": [layer], "vertexColor": True,
               "tint": tint, "blendTint": [0, 0, 0, 0], "clock": {"rate": 1, "offsetSeconds": 0},
               "softIntersection": {"enabled": False, "distance": 1, "bias": 0},
               "highlightExpansion": {"threshold": 1, "gain": 0}, "postExposureWeight": 1,
               "globalColorWeight": 1, "composite": rule.get("composite", "alpha")}
    if surface["composite"] not in ("alpha", "additive"):
        raise ValueError("Unsupported particle blend mode")
    profile = {"schemaVersion": 2, "class": "generic", "features": ["unlit-surface", "unlit-texture-layers"],
               "surface": surface}
    return {"name": source["name"], "alphaMode": "BLEND", "doubleSided": True,
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}},
            "extras": {"azureRenderMaterial": profile}}


def _geometry(project, renderer):
    if int(renderer["mode"]) in (0, 3):
        return {"POSITION": np.array([[-.5, -.5, 0], [.5, -.5, 0], [.5, .5, 0], [-.5, .5, 0]]),
                "TEXCOORD_0": np.array([[0, 1], [1, 1], [1, 0], [0, 0]])}, np.array([0, 1, 2, 0, 2, 3])
    if int(renderer["mode"]) != 4:
        raise ValueError("Particle pools support billboard and mesh renderers")
    ref = renderer["mesh"]
    if ref.get("guid") == "0000000000000000e000000000000000":
        arrays, triangles = builtin_mesh(str(ref["fileID"]))
        return arrays, np.concatenate(triangles).reshape(-1)
    path = project.resolve(ref)
    obj = project.objects(path)[str(ref["fileID"])]
    arrays, triangles = decode_mesh(obj, lambda *args: project.warning(obj, "particle mesh", str(args)))
    if not triangles or "TEXCOORD_0" not in arrays or len(arrays["POSITION"]) > 65535:
        raise ValueError("Particle mesh requires triangles and primary UVs")
    return arrays, np.concatenate(triangles).reshape(-1)


def _custom(module, index):
    # The caller explicitly maps a vector to a vertex attribute. Preserve a
    # disabled stream as absent, even if its serialized curves are populated.
    mode = int(module.get("mode" + str(index), 0))
    if not mode or module.get("enabled") != "1":
        return None
    if mode != 1:
        raise ValueError("Custom particle stream requires vector mode")
    size = int(module["vectorComponentCount" + str(index)])
    if not 1 <= size <= 4:
        raise ValueError("Invalid particle vector length")
    result = []
    for k in range(size):
        curve = module[f"vector{index}_{k}"]
        if int(curve.get("minMaxState", 0)) != 0:
            raise ValueError("Vertex stream expects constant custom data")
        result.append(_number(curve["scalar"], -65536, 65536))
    return result


def _colors(data, slot, seed):
    start = data["InitialModule"]["startColor"]
    def rgba(value):
        return np.array([_number(value.get(k, 1), 0, 1) for k in "rgba"])
    if int(start.get("minMaxState", 0)) == 0:
        return rgba(start["maxColor"])
    t = int.from_bytes(sha256(f"{seed}:{slot}".encode()).digest()[:2], "little") / 65535.
    gradient = start.get("maxGradient", {})
    count = int(gradient.get("m_NumColorKeys", 0))
    if count and int(start.get("minMaxState", 0)) == 4:
        keys = [rgba(gradient["key" + str(i)]) for i in range(count)]
        times = [int(gradient["ctime" + str(i)]) / 65535. for i in range(count)]
        value = np.array([np.interp(t, times, v) for v in np.array(keys).T])
        value[3] = rgba(start["maxColor"])[3]
        return value
    return rgba(start["minColor"]) * (1 - t) + rgba(start["maxColor"]) * t


def _bind_transform(initial, seed=0, slot=0, *, billboard):
    # The sampled scale is the X size. Keep fixed aspect and the centre
    # of a signed roll range on the rigid node so they rotate with the quad.
    transform = {}
    sizes = _axis_sizes(initial)
    if sizes:
        if any(a != b for a, b in sizes):
            bits = sha256(f"size:{seed}:{slot}".encode()).digest()
            transform["scale"] = [
                a + (b-a) * int.from_bytes(bits[i:i+4], "little") / 2**32
                for i, (a, b) in zip((0, 4, 8), sizes)]
        else:
            width, height, depth = (lo for lo, _ in sizes)
            transform["scale"] = [1, height / width, depth / width]
    centre, _ = _roll(initial["startRotation"])
    # The quad's local +Z points towards the eye. Source billboard roll
    # is measured around the viewing ray, which points the other way.
    half = centre * (-.5 if billboard else .5)
    if _symmetric_tilt(initial) is None:
        # Unity applies Z, X, Y in that order. Mirror X and Y rotations for
        # the glTF basis and sample each authored axis independently.
        def angle(axis):
            mid, span = _roll(initial["startRotation" + axis])
            bits = sha256(f"{seed}:{slot}:{axis}".encode()).digest()
            return -.5 * (mid + span * (int.from_bytes(bits[:4], "little") / 2**31 - 1))
        x, y = angle("X"), angle("Y")
        sx, sy, sz = sin(x), sin(y), sin(half)
        cx, cy, cz = cos(x), cos(y), cos(half)
        transform["rotation"] = [cy*sx*cz + sy*cx*sz, sy*cx*cz - cy*sx*sz,
                                 cy*cx*sz - sy*sx*cz, cy*cx*cz + sy*sx*sz]
    elif half:
        transform["rotation"] = [0, 0, sin(half), cos(half)]
    return transform


def particle_model(project, renderer, source, rule, slots, duration, seed, rect):
    if not 1 <= slots <= 4096 or not isfinite(duration) or not .001 <= duration <= 86400:
        raise ValueError("Invalid particle pool capacity or clock duration")
    values, indices = _geometry(project, renderer)
    count = len(values["POSITION"])
    modules = renderer["particle"]["modules"]
    atlas = layout(modules)
    roots = slots * (atlas["frames"] if atlas else 1)
    if roots > 4096 or count * roots > 1_000_000 or len(indices) * roots > 3_000_000:
        raise ValueError("Particle pool exceeds palette, vertex or index budget")
    custom = modules.get("CustomDataModule", {})
    stream = _custom(custom, 0)
    uv = _custom(custom, 1)
    if stream is not None:
        if any(x < 0 or x > 1 for x in stream):
            raise ValueError("COLOR_0 requires normalized custom data")
        stream = np.array(stream + [1] * (4 - len(stream)))
    if uv is not None:
        if len(uv) != 2:
            raise ValueError("TEXCOORD_1 requires two components")
        values["TEXCOORD_1"] = np.tile(uv, (count, 1))
    model = Model()
    shape = {"POSITION": "VEC3", "NORMAL": "VEC3", "TEXCOORD_0": "VEC2", "TEXCOORD_1": "VEC2"}
    attributes = {k: model.accessor(values[k], kind) for k, kind in shape.items() if k in values}
    triangles = model.accessor(indices, "SCALAR", 5123)
    model.data["images"] = [_texture(project, source, rule, mesh=int(renderer["mode"]) == 4)]
    model.data["textures"] = [{"source": 0}]
    model.data["materials"] = [_material(source, rule, rect)]
    palettes, coordinates = {}, {}
    for slot in range(slots):
        color = _colors(modules, slot, seed)
        if stream is not None:
            color *= stream
        transform = _bind_transform(modules["InitialModule"], seed, slot, billboard=int(renderer["mode"]) in (0, 3))
        for tile in tiles(atlas, seed, slot):
            key = tuple(color.round(4)), tile
            if key not in palettes:
                rgba = values.get("COLOR_0", np.ones((count, 4))) * color
                attrs = dict(attributes, COLOR_0=model.accessor(rgba, "VEC4"))
                if tile is not None:
                    if tile not in coordinates:
                        points = (values["TEXCOORD_0"] + tile) / (atlas["width"], atlas["height"])
                        coordinates[tile] = model.accessor(points, "VEC2")
                    attrs["TEXCOORD_0"] = coordinates[tile]
                palettes[key] = len(model.data["meshes"])
                model.data["meshes"].append({"primitives": [
                    {"attributes": attrs, "indices": triangles, "material": 0}]})
            model.data["nodes"].append({"mesh": palettes[key], **transform})
    model.data["scenes"][0]["nodes"] = list(range(roots))
    # A real clip provides a time domain for the graph and enables the rigid
    # joint palette. Native particles supply the root transforms at sample time.
    times = model.accessor([0, duration], "SCALAR")
    origin = model.accessor([[0, 0, 0], [0, 0, 0]], "VEC3")
    model.data["animations"] = [{"name": "Cycle", "samplers": [{"input": times, "output": origin}],
                                  "channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}]}]
    displacement_clip(model, modules)
    return model.finish()


def clock_graph(duration):
    return {"schemaVersion": 6, "initial": "Cycle",
            "parameters": [{"name": "Phase", "type": "float", "default": 0}],
            "states": [{"name": "Cycle", "clip": 0, "loop": False, "duration": duration, "timeParameter": "Phase"}],
            "transitions": []}
