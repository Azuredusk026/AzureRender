"""Small GLB reader and writer for the pinned, single-skin character inputs."""
import base64
import json
import struct
import numpy as np


TYPES = {5120: 'i1', 5121: 'u1', 5122: '<i2', 5123: '<u2', 5125: '<u4', 5126: '<f4'}
SHAPES = {1: 'SCALAR', 2: 'VEC2', 3: 'VEC3', 4: 'VEC4', 16: 'MAT4'}


class Source:
    def __init__(self, content, expanded=None):
        size, = struct.unpack_from('<I', content, 12)
        self.g = json.loads(content[20:20+size])
        self.buffers = [content[28+size:], expanded]

    def raw(self, index):
        view = self.g['bufferViews'][index]
        start = view.get('byteOffset', 0)
        return self.buffers[view['buffer']][start:start+view['byteLength']]

    def array(self, index):
        a = self.g['accessors'][index]
        v = self.g['bufferViews'][a['bufferView']]
        cols = next(c for c, kind in SHAPES.items() if kind == a['type'])
        dtype = np.dtype(TYPES[a['componentType']])
        stride = v.get('byteStride', cols * dtype.itemsize)
        out = np.ndarray((a['count'], cols), dtype, self.raw(a['bufferView']),
                         a.get('byteOffset', 0), strides=(stride, dtype.itemsize))
        if a.get('normalized'):
            return np.maximum(out.astype(float) / np.iinfo(dtype).max, -1)
        return out

    def inverse_bind(self):
        return self.array(self.g['skins'][0]['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)


class Model:
    def __init__(self):
        self.g = dict(asset=dict(version='2.0', generator='AzureRender humanoid_showcase 1',
                                 extras=dict(license='CC0-1.0')),
                      scene=0, scenes=[dict(nodes=[0])], nodes=[], meshes=[], materials=[],
                      bufferViews=[], accessors=[], samplers=[dict(magFilter=9729, minFilter=9987,
                                                                   wrapS=10497, wrapT=10497)],
                      textures=[], images=[])
        self.data = bytearray()

    def add(self, key, entry):
        self.g[key].append(entry)
        return len(self.g[key])-1

    def view(self, data):
        self.data += b'\0' * (-len(self.data) % 4)
        view = dict(buffer=0, byteOffset=len(self.data), byteLength=len(data))
        self.data += data
        return self.add('bufferViews', view)

    def array(self, array, component=5126, bounds=False):
        a = np.asarray(array, dtype=TYPES[component])
        if not np.isfinite(a).all():
            raise ValueError("Non-finite attribute")
        a = a.reshape(len(a), -1)
        row = dict(bufferView=self.view(a.tobytes()), componentType=component,
                   type=SHAPES[a.shape[1]], count=len(a))
        if bounds:
            row.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        return self.add('accessors', row)

    def texture(self, name, encoded):
        image = self.add('images', dict(name=name, mimeType='image/png', bufferView=self.view(encoded)))
        return dict(index=self.add('textures', dict(source=image, sampler=0)))

    def mesh(self, name, attributes, indices, material):
        attrs = {key: self.array(value, 5123 if key == 'JOINTS_0' else 5126, key == 'POSITION')
                 for key, value in attributes.items()}
        idx = np.asarray(indices).reshape(-1)
        if idx.min() < 0 or idx.max() >= min(65536, len(attributes['POSITION'])):
            raise ValueError(f"Triangle outside mesh: {name}")
        primitive = dict(attributes=attrs, indices=self.array(idx, 5123), material=material)
        for index in attrs.values():
            self.g['bufferViews'][self.g['accessors'][index]['bufferView']]['target'] = 34962
        self.g['bufferViews'][self.g['accessors'][primitive['indices']]['bufferView']]['target'] = 34963
        return self.add('meshes', dict(name=name, primitives=[primitive]))

    def save(self, path):
        self.g['buffers'] = [dict(byteLength=len(self.data))]
        if path.suffix == '.gltf':
            uri = 'data:application/octet-stream;base64,' + base64.b64encode(self.data).decode()
            self.g['buffers'][0]['uri'] = uri
            path.write_bytes((json.dumps(self.g, indent=2)+'\n').encode())
            return
        doc = json.dumps(self.g, separators=(',', ':')).encode()
        doc += b' ' * (-len(doc) % 4)
        self.data += b'\0' * (-len(self.data) % 4)
        head = struct.pack('<4sIII4s', b'glTF', 2, 28+len(doc)+len(self.data), len(doc), b'JSON')
        path.write_bytes(head + doc + struct.pack('<I4s', len(self.data), b'BIN\0') + self.data)


def unit(vectors):
    length = np.linalg.norm(vectors, axis=-1, keepdims=True)
    return vectors / np.maximum(length, 1e-10)


def normals(pos, triangles):
    n = np.zeros_like(pos)
    faces = pos[triangles]
    normal = np.cross(faces[:, 1]-faces[:, 0], faces[:, 2]-faces[:, 0])
    for index in triangles.T:
        np.add.at(n, index, normal)
    return unit(n)


def tangents(attrs, triangles):
    """Build a per-vertex orthogonal frame, including mirrored atlas islands."""
    p, uv, n = (attrs[k] for k in ('POSITION', 'TEXCOORD_0', 'NORMAL'))
    a, b, c = np.asarray(triangles).reshape(-1, 3).T
    e, f = p[b]-p[a], p[c]-p[a]
    du, dv = (uv[b]-uv[a]).T
    su, sv = (uv[c]-uv[a]).T
    sign = np.sign(du*sv-su*dv)[:, None]
    t, v = np.zeros_like(n), np.zeros_like(n)
    for i in (a, b, c):
        np.add.at(t, i, unit(e*sv[:, None]-f*dv[:, None])*sign)
        np.add.at(v, i, unit(f*du[:, None]-e*su[:, None])*sign)
    t -= n * (t*n).sum(1, keepdims=True)
    fallback = np.cross(n, np.eye(3)[np.abs(n).argmin(1)])
    t = unit(np.where(np.linalg.norm(t, axis=1, keepdims=True)<1e-6, fallback, t))
    return np.column_stack([t, np.where((np.cross(n, t)*v).sum(1)<0, -1, 1)])
