"""Register face surface islands and a depth-writing transparent lens to a native frame."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[6] / "tools"))
from build_face_sdf import parse_glb


def mesh(path):
    doc, blob = parse_glb(path)
    primitive, = doc["meshes"][0]["primitives"]
    def read(index, width):
        item = doc["accessors"][index]
        view = doc["bufferViews"][item["bufferView"]]
        dtype = np.dtype({5123: "<u2", 5125: "<u4", 5126: "<f4"}[item["componentType"]])
        return np.ndarray((item["count"], width), dtype, buffer=blob,
                          offset=view.get("byteOffset", 0) + item.get("byteOffset", 0),
                          strides=(view.get("byteStride", width*dtype.itemsize), dtype.itemsize))
    return read(primitive["attributes"]["POSITION"], 3), read(primitive["indices"], 1).reshape(-1, 3)


def regions(points, triangles):
    topology = sha256(triangles.astype("<u4").tobytes()).hexdigest()
    if len(points) != 3914 or topology != "eec76fecc2c22b595885d27f62c1de1390b36ab0d3e133106789386f371d623c":
        raise ValueError("Eye and skin seeds require the registered face topology")
    parents = np.arange(len(points))
    def root(vertex):
        while vertex != parents[vertex]:
            parents[vertex] = parents[parents[vertex]]
            vertex = parents[vertex]
        return vertex
    for a, b, c in triangles:
        a, b, c = root(a), root(b), root(c)
        parents[b] = parents[c] = a
    islands = np.array([root(i) for i in range(len(points))])
    # Vertex seeds identify connected components in the registered Face mesh.
    seeds = ([3773, 3393, 3544], [3902, 3426, 3637], [1463])
    labels = np.zeros(len(points), dtype=np.uint8)
    for index, vertices in enumerate(seeds, 1):
        labels[np.isin(islands, islands[vertices])] = index
    return labels


def node_world(frame, path_suffix):
    transforms = {node["id"]: node for node in frame["transforms"]}
    node, = [n for n in transforms.values() if n["path"].endswith(path_suffix)]
    matrix = np.eye(4)
    while node:
        x, y, z, w = [node["rotation"][k] for k in "xyzw"]
        rot = np.array([[1-2*(y*y+z*z), 2*(x*y-w*z), 2*(x*z+w*y)],
                        [2*(x*y+w*z), 1-2*(x*x+z*z), 2*(y*z-w*x)],
                        [2*(x*z-w*y), 2*(y*z+w*x), 1-2*(x*x+y*y)]])
        local = np.eye(4)
        local[:3, :3] = rot @ np.diag([node["scale"][k] for k in "xyz"])
        local[:3, 3] = [node["position"][k] for k in "xyz"]
        matrix = local @ matrix
        node = transforms.get(node["parentId"])
    flip = np.diag([1, 1, -1, 1])
    return flip @ matrix @ flip


def lens_world(frame):
    return node_world(frame, "/m_Glasses/m_Glasses_Lens")


def raster(points, triangles, vertex_labels, matrix, width, height):
    clip = np.c_[points, np.ones(len(points))] @ matrix.T
    assert np.all(clip[:, 3] > 0)
    screen = (clip[:, :2]/clip[:, 3:] * [1, -1] + 1)*[width/2, height/2]
    depth = np.full((height, width), np.inf)
    labels = np.zeros((height, width), dtype=np.uint8)
    for tri in triangles:
        corners = screen[tri]
        x0, y0 = np.maximum(0, np.floor(corners.min(0)).astype(int))
        x1, y1 = np.minimum([width, height], np.ceil(corners.max(0)).astype(int))
        if x0 >= x1 or y0 >= y1:
            continue
        ab, ac = corners[1:] - corners[0]
        det = ab[0]*ac[1]-ab[1]*ac[0]
        if abs(det) < 1e-9:
            continue
        yy, xx = np.mgrid[y0:y1, x0:x1]
        dx, dy = xx+.5-corners[0, 0], yy+.5-corners[0, 1]
        u, v = (dx*ac[1]-dy*ac[0])/det, (ab[0]*dy-ab[1]*dx)/det
        bary = np.stack((1-u-v, u, v), axis=2)
        distance = 1/(bary/clip[tri, 3]).sum(2)
        old = depth[y0:y1, x0:x1]
        nearer = (bary.min(2) >= 0) & (distance < old)
        old[nearer] = distance[nearer]
        labels[y0:y1, x0:x1][nearer] = vertex_labels[tri[0]]
    return depth, labels


def register(frame_path, face_model, lens_model):
    f = json.loads(frame_path.read_bytes())
    if not f["reversedZ"] or f["depthGraphicsFormat"] != "R32_SFloat":
        raise ValueError("Expected a reversed-Z, float32 source depth image")

    def matrix(key):
        return np.array([[f[key][f"m{i}{j}"] for j in range(4)] for i in range(4)])
    vp = matrix("projection") @ matrix("worldToCamera") @ np.diag([1, 1, -1, 1])
    width, height = f["width"], f["height"]
    xyz, tri = mesh(face_model)
    face, labels = raster(xyz, tri, regions(xyz, tri), vp, width, height)
    xyz, tri = mesh(lens_model)
    lens, _ = raster(xyz, tri, np.ones(len(xyz), dtype=np.uint8), vp @ lens_world(f), width, height)
    samples = np.fromfile(frame_path.parent / f["depth"], "<f4").reshape(height, width)[::-1]
    near, far = f["near"], f["far"]
    native = near*far/(near + samples*(far-near))
    behind_lens = (np.abs(lens-native) < .002) & (face > lens)
    direct = (np.abs(face-native) < .002) & ~behind_lens
    return {"leftEye": (labels == 1) & behind_lens, "rightEye": (labels == 2) & behind_lens,
            "skin": (labels == 3) & direct}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("frame", "face_world", "lens", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    np.savez_compressed(args.output, **register(args.frame, args.face_world, args.lens))
