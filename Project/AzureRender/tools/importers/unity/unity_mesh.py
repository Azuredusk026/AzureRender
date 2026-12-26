"""Decode Unity Mesh vertex streams into a portable, embedded glTF 2.0 model."""
import base64
import math

import numpy as np


def vector(value, keys, default=None):
    return [float(value.get(k, default[i] if default else 0)) for i, k in enumerate(keys)]


def position(value):
    x, y, z = vector(value, "xyz")
    return [x, y, -z]


def rotation(value):
    x, y, z, w = vector(value, "xyzw", [0, 0, 0, 1])
    length = math.sqrt(x*x + y*y + z*z + w*w)
    if not length or not math.isfinite(length):
        raise ValueError("Invalid transform quaternion")
    return [-x/length, -y/length, z/length, w/length]


def euler(q):
    x, y, z, w = q
    r02, r12, r22 = 2*(x*z+y*w), 2*(y*z-x*w), 1-2*(x*x+y*y)
    cosine = math.hypot(r12, r22)
    pitch = math.atan2(r12, r22) if cosine > 1e-5 else math.atan2(-2*(y*z+x*w), 1-2*(x*x+z*z))
    roll = math.atan2(2*(x*y-z*w), 1-2*(y*y+z*z)) if cosine > 1e-5 else 0
    return list(map(math.degrees, (pitch, math.atan2(r02, cosine), roll)))


FORMATS = ("<f4", "<f2", "u1", "i1", "<u2", "<i2", "u1", "i1", "<u2", "<i2", "<u4", "<i4")
NORMALIZERS = {2: 255, 3: 127, 4: 65535, 5: 32767}
CHANNELS = {0: "POSITION", 1: "NORMAL", 2: "TANGENT", 3: "COLOR_0", 4: "TEXCOORD_0",
            5: "TEXCOORD_1", 12: "WEIGHTS_0", 13: "JOINTS_0"}


class Model:
    def __init__(self):
        self.data = {"asset": {"version": "2.0", "generator": "Azure Unity Importer"},
                     "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [], "meshes": [],
                     "bufferViews": [], "accessors": []}
        self.buffer = bytearray()

    def accessor(self, rows, kind, component=5126):
        dtype = {5126: "<f4", 5125: "<u4", 5123: "<u2"}[component]
        a = np.ascontiguousarray(rows, dtype=dtype)
        if not len(a) or not np.isfinite(a).all():
            raise ValueError("Empty or non-finite glTF accessor")
        offset = (len(self.buffer)+3) & ~3
        self.buffer.extend(bytes(offset-len(self.buffer)))
        self.buffer.extend(a.tobytes())
        views = self.data["bufferViews"]
        row = {"bufferView": len(views), "componentType": component, "type": kind, "count": len(a)}
        if kind in ("VEC3", "SCALAR"):
            row.update(min=np.atleast_1d(a.min(axis=0)).tolist(), max=np.atleast_1d(a.max(axis=0)).tolist())
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": a.nbytes})
        self.data["accessors"].append(row)
        return len(self.data["accessors"])-1

    def finish(self):
        encoded = base64.b64encode(self.buffer).decode("ascii")
        self.data["buffers"] = [{"uri": "data:application/octet-stream;base64," + encoded,
                                 "byteLength": len(self.buffer)}]
        return self.data


def vertex_arrays(data, warn):
    vertex = data["m_VertexData"]
    count = int(vertex["m_VertexCount"])
    if not 0 < count <= 4_000_000:
        raise ValueError("Unsupported Unity vertex count")
    raw = bytes.fromhex(vertex["_typelessdata"])
    streams = {}
    channels = []
    for index, ch in enumerate(vertex["m_Channels"]):
        dim = int(ch["dimension"]) & 15
        if not dim:
            continue
        fmt, stream, offset = int(ch["format"]), int(ch["stream"]), int(ch["offset"])
        if not 0 <= fmt < len(FORMATS) or not 1 <= dim <= 4 or offset < 0 or stream < 0:
            raise ValueError("Invalid vertex channel")
        dtype = np.dtype(FORMATS[fmt])
        streams[stream] = max(streams.get(stream, 0), offset + dtype.itemsize*dim)
        channels.append((index, stream, offset, dim, fmt, dtype))
    starts, cursor = {}, 0
    for stream, stride in sorted(streams.items()):
        starts[stream] = cursor
        cursor = (cursor + count*stride + 15) & ~15
    arrays = {}
    for index, stream, offset, dim, fmt, dtype in channels:
        if index not in CHANNELS:
            warn(f"m_Channels[{index}]", "unsupported-mesh-channel")
            continue
        if starts[stream] + (count-1)*streams[stream] + offset + dtype.itemsize*dim > len(raw):
            raise ValueError("Unity vertex stream is truncated: " + CHANNELS[index])
        values = np.ndarray((count, dim), dtype, raw, starts[stream]+offset,
                            (streams[stream], dtype.itemsize)).astype("float64")
        if fmt in NORMALIZERS:
            values = np.maximum(-1, values / NORMALIZERS[fmt])
        key = CHANNELS[index]
        if not np.isfinite(values).all():
            raise ValueError("Non-finite mesh vertex attribute " + key)
        # The storage stride includes the padding of a SIMD-aligned normal.
        if key == "NORMAL" and dim == 4:
            values = values[:, :3]
            dim = 3
        if key in ("POSITION", "NORMAL") and dim != 3 or key.startswith("TEXCOORD") and dim < 2:
            raise ValueError("Invalid component count for " + key)
        if key == "JOINTS_0" and (values.min() < 0 or values.max() > 65535 or np.any(values != np.floor(values))):
            raise ValueError("Invalid skin joint index")
        if key == "WEIGHTS_0" and (values.min() < 0 or np.any(values.sum(axis=1) <= 0)):
            raise ValueError("Invalid skin weights")
        if key in ("POSITION", "NORMAL", "TANGENT"):
            values[:, 2] *= -1
            if key == "TANGENT":
                # Reflection and vertical UV inversion each reverse tangent handedness.
                if dim != 4:
                    raise ValueError("Invalid tangent dimension")
        elif key.startswith("TEXCOORD"):
            values = values[:, :2]
            values[:, 1] = 1-values[:, 1]
        arrays[key] = values
    if "POSITION" not in arrays:
        raise ValueError("Mesh requires positions")
    joints, weights = arrays.get("JOINTS_0"), arrays.get("WEIGHTS_0")
    if joints is not None and joints.shape[1] == 1 and weights is None:
        arrays["WEIGHTS_0"] = np.ones_like(joints)
    elif (joints is None) != (weights is None) or joints is not None and joints.shape != weights.shape:
        raise ValueError("Inconsistent joint and weight channels")
    return arrays


def builtin_mesh(file_id):
    """Canonical unit quad and cube in the engine basis, split vertices at UV seams."""
    axes = {"10210": [(2, 1)], "10202": [(axis, sign) for axis in range(3) for sign in (1, -1)]}
    if file_id not in axes:
        raise ValueError("Unsupported Unity built-in Mesh fileID " + file_id)
    vertices, normals, texcoords, triangles = [], [], [], []
    for axis, sign in axes[file_id]:
        normal = np.eye(3)[axis] * sign
        up = np.eye(3)[1 if axis != 1 else 2]
        right = np.cross(up, normal)
        center = normal * (.5 if file_id == "10202" else 0.)
        offset = len(vertices)
        for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
            vertices.append(center + (u-.5)*right + (v-.5)*up)
            normals.append(normal)
            texcoords.append((u, 1-v))
        triangles.extend(np.array([[0, 1, 2], [0, 2, 3]]) + offset)
    return ({"POSITION": np.array(vertices), "NORMAL": np.array(normals),
             "TEXCOORD_0": np.array(texcoords)}, [np.array(triangles)])


def decode_mesh(obj, warn):
    data = obj.data
    if obj.kind == "BuiltinMesh":
        return builtin_mesh(obj.source_id)
    if int(data.get("serializedVersion", 9)) < 9:
        raise ValueError("Legacy Mesh serialization requires a format adapter")
    arrays = vertex_arrays(data, warn)
    count = len(arrays["POSITION"])
    index_size = 4 if int(data.get("m_IndexFormat", 0)) == 1 else 2
    indices = np.frombuffer(bytes.fromhex(data["m_IndexBuffer"]), dtype=f"<u{index_size}")
    triangles = []
    for sub in data["m_SubMeshes"]:
        if int(sub.get("topology", 0)) or int(sub["firstByte"]) % index_size:
            raise ValueError("Expected aligned triangle submesh")
        start = int(sub["firstByte"])//index_size
        size = int(sub["indexCount"])
        if size <= 0 or size%3 or start < 0 or start+size > len(indices):
            raise ValueError("Invalid triangle index range")
        tri = indices[start:start+size].astype("int64").reshape((-1, 3)) + int(sub.get("baseVertex", 0))
        if tri.min() < 0 or tri.max() >= count:
            raise ValueError("Invalid vertex index")
        triangles.append(tri[:, [0, 2, 1]])
    return arrays, triangles


def unbatch(arrays, triangles, first, count, to_local):
    """Recover only the vertices owned by the renderer, in its local basis."""
    if first < 0 or count <= 0 or first + count > len(triangles):
        raise ValueError("Static batch submesh range exceeds source mesh")
    subset = triangles[first:first+count]
    used, remap = np.unique(np.concatenate(subset).ravel(), return_inverse=True)
    result = {key: values[used] for key, values in arrays.items()}
    linear = to_local[:3, :3]
    result["POSITION"] = result["POSITION"] @ linear.T + to_local[:3, 3]
    for attr in ("NORMAL", "TANGENT"):
        if attr not in result:
            continue
        matrix = np.linalg.inv(linear) if attr == "NORMAL" else linear.T
        directions = result[attr][:, :3] @ matrix
        lengths = np.linalg.norm(directions, axis=1, keepdims=True)
        result[attr][:, :3] = directions / np.where(lengths > 0, lengths, 1.)
    remap = remap.reshape(-1, 3)
    if np.linalg.det(linear) < 0:
        remap = remap[:, [0, 2, 1]]
        if "TANGENT" in result:
            result["TANGENT"][:, 3] *= -1
    return result, np.split(remap, np.cumsum([len(t) for t in subset[:-1]]))


def mesh(model, obj, materials, warn, *, batch=None, cache=None):
    data = obj.data
    identity = obj.path, obj.source_id
    if batch:
        if data.get("m_Shapes", {}).get("channels") or data.get("m_BindPose"):
            raise ValueError("Static batch cannot carry morph or skin bindings")
        if identity not in cache:
            cache[identity] = decode_mesh(obj, warn)
        arrays, triangles = unbatch(*cache[identity], *batch)
    else:
        arrays, triangles = decode_mesh(obj, warn)
    if len(materials) != len(triangles):
        warn("m_SubMeshes", "material-slot-count-differs-from-submesh-count")
    attrs = {}
    for key, values in arrays.items():
        width = values.shape[1]
        if key in ("JOINTS_0", "WEIGHTS_0") and width < 4:
            values = np.pad(values, ((0, 0), (0, 4-width)))
            width = 4
        attrs[key] = model.accessor(values, "VEC" + str(width), 5123 if key == "JOINTS_0" else 5126)
    count = len(arrays["POSITION"])
    primitives = []
    for slot, tri in enumerate(triangles):
        prim = {"attributes": dict(attrs), "indices": model.accessor(tri.ravel(), "SCALAR", 5125)}
        if slot < len(materials) and materials[slot] is not None:
            prim["material"] = materials[slot]
        primitives.append(prim)
    if not primitives:
        raise ValueError("Mesh has no submeshes")
    result = {"name": data.get("m_Name", "Mesh"), "primitives": primitives}
    shapes = data.get("m_Shapes", {})
    names, targets = [], []
    for channel in shapes.get("channels", []):
        if int(channel.get("frameCount", 1)) != 1:
            raise ValueError("Multi-frame blend shape requires a piecewise weight mapping")
        frame_index = int(channel["frameIndex"])
        if float(shapes["fullWeights"][frame_index]) != 100:
            raise ValueError("Blend shape requires a 100 percent reference frame")
        shape = shapes["shapes"][frame_index]
        block = np.zeros((count, 3))
        normal = np.zeros_like(block)
        first = int(shape["firstVertex"])
        for v in shapes["vertices"][first:first+int(shape["vertexCount"])]:
            block[int(v["index"])] = position(v["vertex"])
            if "normal" in v:
                normal[int(v["index"])] = position(v["normal"])
        target = {"POSITION": model.accessor(block, "VEC3")}
        if np.any(normal):
            target["NORMAL"] = model.accessor(normal, "VEC3")
        targets.append(target)
        names.append(channel["name"])
    if targets:
        result["extras"] = {"targetNames": names}
        result["weights"] = [0.0]*len(names)
        for prim in primitives:
            prim["targets"] = targets
    model.data["meshes"].append(result)
    return names
