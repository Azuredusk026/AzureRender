"""为海洋工程的静态网格和骨骼动画写入内嵌 glTF 2.0 资源。"""
import base64
import io
import json

import numpy as np
from PIL import Image

from marine_geometry import SEED, tangents


def uri(mime, data):
    return "data:"+mime+";base64,"+base64.b64encode(data).decode("ascii")


class Gltf:
    def __init__(self, name, version):
        self.data = bytearray()
        self.document = dict(asset=dict(version="2.0", generator=version, extras=dict(seed=SEED)),
                             scene=0, scenes=[dict(nodes=[0])], nodes=[dict(name=name, mesh=0)],
                             meshes=[dict(primitives=[])], materials=[], textures=[], images=[],
                             accessors=[], bufferViews=[])

    def buffer(self, values, kind, *, indices=False, joints=False, animation=False):
        array = np.asarray(values)
        code = 5123 if joints or (indices and array.max() < 65535) else 5125 if indices else 5126
        array = array.astype({5123: "<u2", 5125: "<u4", 5126: "<f4"}[code], copy=False)
        self.data.extend(bytes(-len(self.data) % 4))
        views = self.document["bufferViews"]
        view = dict(buffer=0, byteOffset=len(self.data), byteLength=array.nbytes)
        if not animation:
            view["target"] = 34963 if indices else 34962
        views.append(view)
        self.data.extend(array.tobytes())
        item = dict(bufferView=len(views)-1, componentType=code, type=kind, count=len(array))
        if kind == "VEC3" or (animation and kind == "SCALAR"):
            rows = array.reshape(len(array), -1)
            item.update(min=rows.min(axis=0).tolist(), max=rows.max(axis=0).tolist())
        self.document["accessors"].append(item)
        return len(self.document["accessors"])-1

    def texture(self, values):
        stream = io.BytesIO()
        image = Image.fromarray(np.rint(np.clip(values, 0., 255.)).astype(np.uint8))
        image.save(stream, format="PNG")
        index = len(self.document["images"])
        self.document["images"].append(dict(uri=uri("image/png", stream.getvalue())))
        self.document["textures"].append(dict(source=index))
        return dict(index=index)

    def primitive(self, p, n, uv, faces, material, *, maps=None, skin=None):
        attributes = dict(POSITION=self.buffer(p, "VEC3"), NORMAL=self.buffer(n, "VEC3"))
        if maps is not None:
            color, normal, params = maps
            attributes.update(TEXCOORD_0=self.buffer(uv, "VEC2"),
                              TANGENT=self.buffer(tangents(p, n, uv, faces), "VEC4"))
            material["pbrMetallicRoughness"].update(baseColorTexture=self.texture(color),
                                                   metallicRoughnessTexture=self.texture(params))
            material["normalTexture"] = self.texture(normal)
        if skin is not None:
            joints, weights = skin
            attributes.update(JOINTS_0=self.buffer(joints, "VEC4", joints=True),
                              WEIGHTS_0=self.buffer(weights, "VEC4"))
        item = dict(attributes=attributes, material=len(self.document["materials"]),
                    indices=self.buffer(faces.ravel(), "SCALAR", indices=True))
        self.document["meshes"][0]["primitives"].append(item)
        self.document["materials"].append(material)

    def rig(self, name, positions, parents, times, rotations):
        """按父节点顺序组装平移绑定姿态和循环旋转曲线。"""
        count = len(positions)
        if not count or count != len(parents) or count != len(rotations) or parents[0] != -1:
            raise ValueError("骨架和旋转数据不对应")
        if any(not 0 <= parent < i for i, parent in enumerate(parents) if i):
            raise ValueError("父骨必须位于子骨之前")
        times = np.asarray(times, dtype="<f4")
        if (times.ndim != 1 or len(times) < 2 or not np.isfinite(times).all()
                or times[0] != 0. or np.any(np.diff(times) <= 0.)):
            raise ValueError("循环动画时间必须从零开始并严格递增")
        if not any(track is not None for track in rotations):
            raise ValueError("循环动画至少需要一条旋转曲线")
        nodes = self.document["nodes"]
        nodes[0]["skin"] = 0
        self.document["scenes"][0]["nodes"].append(1)
        inverse = np.tile(np.eye(4), (count,1,1))
        clock = self.buffer(times, "SCALAR", animation=True)
        clip = dict(name=name, samplers=[], channels=[])
        for i, (pos, parent, track) in enumerate(zip(positions, parents, rotations)):
            offset = np.array(pos, dtype=float)
            if i:
                offset -= positions[parent]
                nodes[parent+1].setdefault("children", []).append(i+1)
            nodes.append(dict(name=name+"-"+str(i), translation=offset.tolist()))
            inverse[i,3,:3] = -np.array(pos)
            if track is None:
                continue
            track = np.array(track, dtype=float)
            if (track.shape != (len(times), 4) or not np.allclose(np.linalg.norm(track, axis=1), 1., atol=1.e-6)
                    or not np.allclose(track[0], track[-1], atol=1.e-6)):
                raise ValueError("旋转曲线需要首尾相接的单位四元数")
            track[-1] = track[0]
            keys = self.buffer(track, "VEC4", animation=True)
            sampler = len(clip["samplers"])
            clip["samplers"].append(dict(input=clock, output=keys, interpolation="LINEAR"))
            clip["channels"].append(dict(sampler=sampler, target=dict(node=i+1, path="rotation")))
        matrices = self.buffer(inverse, "MAT4", animation=True)
        self.document["skins"] = [dict(inverseBindMatrices=matrices, joints=list(range(1,count+1)), skeleton=1)]
        self.document["animations"] = [clip]

    def encode(self):
        self.document["buffers"] = [dict(byteLength=len(self.data), uri=uri("application/octet-stream", self.data))]
        return (json.dumps(self.document, allow_nan=False, separators=(",", ":"))+"\n").encode("utf-8")
