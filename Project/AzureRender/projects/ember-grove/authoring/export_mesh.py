"""从 Blender 中按部件导出静态 GLB。保留画笔颜色、遮罩及局部梳向。"""
import json
import math
from pathlib import Path
import struct
import zlib

import bpy
from mathutils import Vector


def axes(v):
    return (v.x, v.z, -v.y)


def chart(v):
    x, y, z = axes(v)
    scale = max(1e-8, abs(x) + abs(y) + abs(z))
    x, y = x / scale, y / scale
    if z < 0:
        x, y = math.copysign(1 - abs(y), x), math.copysign(1 - abs(x), y)
    return ((x + 1) * .5, (y + 1) * .5)


def pixel(channel):
    value = max(0., min(1., channel))
    return round(255 * (12.92 * value if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055))


def png(width, height, rows):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    info = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", info)
            + chunk(b"IDAT", zlib.compress(b"".join(b"\0" + row for row in rows), 9)) + chunk(b"IEND", b""))


def export_part(part, objects, path, generated=None):
    payload = bytearray()
    doc = {"asset": {"version": "2.0", "generator": "Blender " + bpy.app.version_string + " / Ember Grove 1"},
           "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": part}],
           "meshes": [{"primitives": []}], "materials": [], "textures": [], "images": [],
           "samplers": [{"magFilter": 9729, "minFilter": 9729, "wrapS": 33071, "wrapT": 33071}],
           "accessors": [], "bufferViews": []}

    def view(data):
        offset = len(payload)
        payload.extend(data)
        payload.extend(b"\0" * (-len(data) % 4))
        doc["bufferViews"].append({"buffer": 0, "byteOffset": offset, "byteLength": len(data)})
        return len(doc["bufferViews"]) - 1

    def accessor(values, n=3, kind="f", bounds=False):
        pack = struct.Struct("<" + str(n) + kind).pack
        raw = b"".join(pack(*v) for v in values)
        desc = {"bufferView": view(raw), "componentType": {"f": 5126, "I": 5125, "H": 5123}[kind],
                "count": len(values), "type": "SCALAR" if n == 1 else "VEC" + str(n)}
        if bounds:
            desc.update(min=[min(c) for c in zip(*values)], max=[max(c) for c in zip(*values)])
        if kind == "H" and n == 4:
            desc["normalized"] = True
        doc["accessors"].append(desc)
        return len(doc["accessors"]) - 1

    for obj in sorted(objects, key=lambda ob: ob.name):
        mesh = obj.data
        mesh.calc_loop_triangles()
        # The local origin is the runtime pivot. The .blend arranges parts for inspection.
        # A hidden collection may have no evaluated matrix_local. Read the
        # object's authored transform even when the dependency graph skips it.
        matrix = obj.matrix_basis.copy()
        matrix.translation -= Vector(obj["pivot"])
        normal = matrix.to_3x3().inverted().transposed()
        pts = [axes(matrix @ v.co) for v in mesh.vertices]
        normals = [(normal @ v.normal).normalized() for v in mesh.vertices]
        indices = [tuple(tri.vertices) for tri in mesh.loop_triangles]
        uv = [v.vector[:2] for v in mesh.attributes["Chart"].data]
        attr = {}
        texture = (generated or {}).get(obj.name)
        if "Coat" in mesh.attributes:
            colors = [v.color[:3] for v in mesh.attributes["Coat"].data]
            lengths = [x.value for x in mesh.attributes["Length"].data]
            flow = [matrix.to_3x3() @ v.vector for v in mesh.attributes["Comb"].data]
            width = obj["columns"]
            if len(colors) % width:
                raise ValueError("Rebuild the paint grid after topology edits on " + obj.name)
            # Preserve continuous sculpted normals. Split just the UV seam at export,
            # so triangles there sample the adjacent texels rather than the whole iris.
            total = len(pts)
            uv = [(u * width / (width + 1), v) for u, v in uv]
            rows = []
            for first in range(0, total, width):
                for values in (pts, normals, colors, lengths, flow):
                    values.append(values[first])
                uv.append((1. - .5 / (width + 1), uv[first][1]))
                row = colors[first:first+width] + [colors[first]]
                rows.append(bytes(pixel(c) for v in row for c in v))
            for i, tri in enumerate(indices):
                if any(k % width == width - 1 for k in tri):
                    indices[i] = tuple(total + k // width if k % width == 0 else k for k in tri)
            attr["COLOR_0"] = accessor([tuple(round(min(1., max(0., x)) * 65535) for x in (*c, t))
                                        for c, t in zip(colors, lengths)], 4, "H")
            attr["TEXCOORD_1"] = accessor([chart(f if f.length > 1.e-5 else n)
                                           for f, n in zip(flow, normals)], 2)
            texture = png(width + 1, len(rows), rows)
        attr["POSITION"] = accessor(pts, bounds=True)
        attr["NORMAL"] = accessor([axes(v) for v in normals])
        indices = [(v,) for tri in indices for v in tri]
        attr["TEXCOORD_0"] = accessor(uv, 2)
        material = obj.data.materials[0]
        pbr = {"baseColorFactor": [*material.diffuse_color[:3], 1.],
               "roughnessFactor": material.roughness, "metallicFactor": material.metallic}
        if texture:
            pbr["baseColorTexture"] = {"index": len(doc["textures"])}
            doc["textures"].append({"sampler": 0, "source": len(doc["images"])})
            doc["images"].append({"bufferView": view(texture), "mimeType": "image/png"})
        mat = {"name": obj.name, "pbrMetallicRoughness": pbr, "doubleSided": bool(obj.get("double", False))}
        if "radiance" in obj:
            mat["extras"] = {"azureRenderMaterial": {"schemaVersion": 2, "class": "generic",
                "features": ["unlit-surface"], "radianceScale": obj["radiance"],
                "surface": {"schemaVersion": 1, "lighting": "unlit"}}}
        prim = {"attributes": attr, "indices": accessor(indices, 1, "H" if len(pts) < 65536 else "I"),
                "material": len(doc["materials"])}
        if not obj.get("shadow", True):
            prim["extras"] = {"azureCastShadows": False}
        doc["materials"].append(mat)
        doc["meshes"][0]["primitives"].append(prim)

    doc["buffers"] = [{"byteLength": len(payload)}]
    info = json.dumps(doc, separators=(",", ":")).encode()
    info += b" " * (-len(info) % 4)
    header = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(info) + len(payload), len(info), b"JSON")
    path.write_bytes(header + info + struct.pack("<I4s", len(payload), b"BIN\0") + payload)
    print(part, len(objects), path.stat().st_size, "bytes")


def export(root, generated=None):
    bpy.context.view_layer.update()
    destination = Path(root) / "assets"
    destination.mkdir(parents=True, exist_ok=True)
    parts = {}
    for ob in bpy.context.scene.objects:
        if ob.type == "MESH" and ob.get("part"):
            parts.setdefault(ob["part"], []).append(ob)
    for name, objects in parts.items():
        export_part(name, objects, destination / (name + ".glb"), generated)
