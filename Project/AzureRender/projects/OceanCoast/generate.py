"""Deterministic glTF for the OceanCoast project. All coordinates are metres."""
import argparse
import base64
import hashlib
import io
import json
from pathlib import Path
import shutil
import tempfile

import numpy as np
from PIL import Image


ROOT = Path(__file__).resolve().parent
SEED = 36201
VERSION = "OceanCoast 2"
BOUNDS = (-32, 72, -56, 12)


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def bed_profile():
    level = json.loads((ROOT/'assets/coast.azurelevel').read_text(encoding='utf8'))
    node = next(n for n in level['nodes'] if n['id'] == 'water')
    return node['components']['azure.shoreline']['data']


PROFILE = bed_profile()


def shore_distance(x, z, profile=PROFILE):
    angle = np.deg2rad(profile['landwardDegrees'])
    nx, nz = np.cos(angle), np.sin(angle)
    tangent = nz*x - nx*z
    d = nx*x + nz*z - profile['shorelineOffsetMeters']
    for field in ('primaryBend', 'secondaryBend'):
        amplitude, wavelength, phase = profile[field]
        d += amplitude*np.sin(2*np.pi*tangent/max(.5, abs(wavelength))+phase)
    return d


def beach(x, z):
    d = shore_distance(x, z)
    ripples = .005*np.sin(13*d + np.sin(x*2.5)) + .012*np.sin(3.1*d + x*1.4)
    berm = .21 * smooth(4, 8, d)
    return PROFILE['beachGrade']*d + berm + ripples - .12*np.maximum(0, -d-7)


def unit(v):
    return v / np.maximum(1e-10, np.linalg.norm(v, axis=-1, keepdims=True))


def grid(x, z):
    # The first triangle runs along +Z then +X, so the beach faces up.
    u, v = np.meshgrid(x, z)
    i = np.arange(u.size).reshape(u.shape)[:-1, :-1].reshape(-1, 1)
    n = len(x)
    return u.ravel(), v.ravel(), (i + [0, n, 1, 1, n, n+1]).reshape(-1, 3)


def terrain():
    x, z, faces = grid(np.r_[np.linspace(-32, 20, 391), np.linspace(21, 72, 52)],
                       np.r_[np.linspace(-56, -20, 37), np.linspace(-19.8, 12, 160)])
    y = beach(x, z)
    eps = .01
    normal = unit(np.stack([beach(x-eps, z)-beach(x+eps, z), np.full_like(x, 2*eps),
                            beach(x, z-eps)-beach(x, z+eps)], axis=1))
    # Keep a nonzero cross-shore gradient on dry sand above the wet band.
    d = shore_distance(x, z)
    v = .58 - .26*np.tanh(1.65*y) - .019*d
    uv = np.stack([(x-.42*z)/7.3, np.clip(v, .012, .988)], axis=1)
    return np.stack([x, y, z], axis=1), normal, uv, faces


def noise(rng, size, count):
    # Periodic bilinear value noise for a seamless texture.
    coords = np.arange(size, dtype=np.float32)*count/size
    i = coords.astype(int)
    t = smooth(0, 1, coords-i)
    a = rng.standard_normal((count, count)).astype(np.float32)
    row = a[:, i]*(1-t) + a[:, (i+1) % count]*t
    return row[i]*(1-t[:, None]) + row[(i+1) % count]*t[:, None]


def surface_maps(sand):
    rng = np.random.default_rng(SEED + int(sand))
    size = 1024 if sand else 512
    a, b, c, d, e = [noise(rng, size, n) for n in (5, 19, 53, 134, size)]
    y, x = np.mgrid[:size, :size]/size
    if sand:
        wet = smooth(.13, .48, y + .017*a + .009*b)
        band = np.sin(89*y + 2*a + .7*b + .13*c)
        color = np.array([221, 191, 145]) - wet[..., None]*[72, 72, 61]
        grain = 3*a + 2*b + 2*c + 4*d + 16*e + band*2
        grain -= 50*(e < -1.94) + 19*(d > 1.6)
        rough = .85 - wet*.52 + .045*c + .04*e
    else:
        grain = 12*a + 10*b + 9*c + 9*d + 10*e
        vein = np.abs(np.sin(np.pi*(18*y + 3*x) + a + .31*b))
        grain += 26*(vein < .12) - 25*(np.abs(b+.22*c) < .07)
        color = np.array([126, 118, 111]) + a[..., None]*[5, 2, -1]
        rough = .71 + .08*b + .07*c
    rgb = np.clip(color+grain[..., None], 1, 255).astype('uint8')
    orm = np.stack([np.ones_like(rough), np.clip(rough, .15, 1), np.zeros_like(rough)], axis=-1)
    return rgb, (255*orm).astype('uint8')


def basalt(rng, centre, radius, density, yaw):
    """Faceted eroded superellipsoid. All six cube faces share the same displacement."""
    axis = np.linspace(-1, 1, density+1)
    a, b, indices = grid(axis, axis)
    directions = []
    for k in range(3):
        for sign in (-1, 1):
            face = np.stack([a, b, np.full_like(a, sign)], axis=1)
            directions.append(np.roll(face, k, axis=1)[indices])
    p = np.concatenate(directions)
    p = p / np.sum(abs(p)**3.6, axis=-1, keepdims=True)**(1/3.6)
    x, y, z = p.transpose(2, 0, 1)
    phase, tilt = rng.uniform(0, 6), rng.uniform(-.34, .34)
    rough = (.089*np.sin(3*x + 2*z + phase)*np.cos(4*y-z)
             + .045*np.cos(8*z + y*3 + phase) + .023*np.sin(x*15 + 7*y - 8*z))
    p = p * (1+rough[..., None])
    p[..., 0] += .21*y
    p[..., 1] += tilt*x + .13*z + .055*np.sin(4*x+phase)
    p *= radius
    cs, sn = np.cos(yaw), np.sin(yaw)
    p = p @ np.array([[cs, 0, sn], [0, 1, 0], [-sn, 0, cs]])
    normal = unit(np.cross(p[:, 1]-p[:, 0], p[:, 2]-p[:, 0]))
    flip = np.sum(normal*p.mean(axis=1), axis=1) < 0
    p[flip] = p[flip, ::-1]
    normal[flip] *= -1
    # Blend adjacent facets at shared positions, retaining a hard break at
    # overhangs. Triangle normals still select a consistent texture projection.
    flat = np.repeat(normal, 3, axis=0)
    xyz = p.reshape(-1, 3)+centre
    _, inverse = np.unique(np.round(xyz, 5), axis=0, return_inverse=True)
    inverse = inverse.reshape(-1)
    accumulated = np.zeros((int(inverse.max())+1, 3))
    np.add.at(accumulated, inverse, flat)
    shared = unit(accumulated)[inverse]
    blend = .84*smooth(.53, .91, np.sum(flat*shared, axis=1, keepdims=True))
    normal = unit(flat + (shared-flat)*blend)
    # Planar projections avoid singularities on slab tops and steep side walls.
    dim = np.argmax(abs(flat), axis=1)
    uv = np.stack([np.where(dim == 0, xyz[:, 2], xyz[:, 0]),
                   np.where(dim == 1, xyz[:, 2], -xyz[:, 1])], axis=1)
    uv[:, 1] += uv[:, 0]*.17
    return xyz, normal, uv/max(1.6, radius[0]*.46)


def outcrops(make_rock=basalt):
    rng = np.random.default_rng(SEED)
    # Large submerged foundations tie the high ridges to the beach.
    ridges = [
        (-4.3, -.65, -1.8, 1.7, 1.56, 1.31), (-5.8, -.57, -2.5, 1.32, 1.24, .97),
        (-2.65, -.36, -.52, .60, .58, .44), (3.95, -.50, -3.5, 1.05, 1.01, .84),
        (5.4, -.7, -3.8, 1.01, .86, .93), (8.6, -.26, -7, 1.7, 1.32, 1.85),
        (21, -1.2, -24, 8.3, 4.5, 6), (27, -.8, -24, 7, 7.1, 6.5),
        (36, -1, -29, 9, 9.8, 7), (48, -.8, -33, 14, 9, 10),
        (12, -1.1, -28, 2.7, 2.65, 1.9), (12.1, .45, -28, 1.33, 3.4, 1.34),
        (-46, -1.3, -69, 5.3, 6.3, 5.8), (-48, 3, -69, 2.7, 6.2, 2.8),
        (-39, -.6, -66, 2.8, 2.9, 2.4), (-88, -3, -123, 23, 9, 14),
        (-128, -3, -124, 29, 16, 22), (112, -5, -211, 56, 17, 42),
    ]
    for x, y, z, w, h, depth in ridges:
        yield 1, make_rock(rng, (x, y, z), (w, h, depth), 15 if w < 3 else 12, -.27)
        for _ in range(9):
            size = rng.uniform(.17, .63)*w
            pos = (x + rng.uniform(-1.45, 1.45)*w, -.23*size, z+rng.uniform(.3, 1.25)*depth)
            yield 2, make_rock(rng, pos, (size, size*rng.uniform(.46, .98), size*.71), 7, rng.uniform(-.7, .35))
    for x0, z0, scale, count in [(2.6, 1.85, .32, 52), (-2.4, 1.8, .24, 38),
                                  (4, -2.5, .48, 51), (.3, 2.9, .057, 54),
                                  (6.7, 1.2, .14, 46), (7.2, 1.7, .05, 89), (10.6, -1.1, .32, 26)]:
        for _ in range(count):
            x, z = rng.normal(x0, .91), rng.normal(z0, .61)
            size = scale * rng.uniform(.28, 1)**2.8
            yield rng.choice([1, 2, 3]), make_rock(rng, (x, beach(x, z)-.08*size, z),
                                                  (size, .53*size, .72*size), 5, rng.uniform(-3, 3))


def png_uri(rgb):
    data = io.BytesIO()
    Image.fromarray(rgb).save(data, format="PNG", compress_level=4)
    return "data:image/png;base64," + base64.b64encode(data.getvalue()).decode()


def weathered_outcrops(append):
    from rock_surface import geometry, make_rock, mineral_maps

    pieces = [geometry(rock, variant) for variant, rock in outcrops(make_rock)]
    xyz, normal, uv, faces = zip(*pieces)
    offsets = np.cumsum([0] + [len(points) for points in xyz[:-1]])
    indices = np.concatenate([f + base for f, base in zip(faces, offsets)])
    append(1, np.concatenate(xyz), np.concatenate(normal), np.concatenate(uv), indices)
    return mineral_maps(SEED + 2)


def generate(*, weathered_rocks=False):
    data = bytearray()
    views, accessors, primitives, materials = [], [], [], []

    def accessor(array, kind):
        index = len(views)
        chunk = np.asarray(array, dtype="<u4" if kind == "SCALAR" else "<f4")
        views.append(dict(buffer=0, byteOffset=len(data), byteLength=chunk.nbytes))
        data.extend(chunk.tobytes())
        entry = dict(bufferView=index, componentType=5125 if kind == "SCALAR" else 5126,
                     count=len(chunk), type=kind)
        if kind == "VEC3":
            entry.update(min=chunk.min(axis=0).tolist(), max=chunk.max(axis=0).tolist())
        accessors.append(entry)
        return index

    def append(index, xyz, normals, uv, triangles):
        attrs = dict(POSITION=accessor(xyz, 'VEC3'), NORMAL=accessor(normals, 'VEC3'),
                     TEXCOORD_0=accessor(uv, 'VEC2'))
        primitives.append(dict(attributes=attrs, indices=accessor(triangles.flatten(), 'SCALAR'), material=index))

    append(0, *terrain())
    if weathered_rocks:
        rocks = weathered_outcrops(append)
        palette = [('sand', [1., 1., 1.], 1.), ('weathered rock', [1., 1., 1.], 1.)]
    else:
        groups = {1: [], 2: [], 3: []}
        for index, arrays in outcrops():
            groups[index].append(arrays)
        for index, pieces in groups.items():
            p, n, uv = [np.concatenate(parts) for parts in zip(*pieces)]
            append(index, p, n, uv, np.arange(len(p)))
        rocks = surface_maps(False)
        palette = [('sand', [1, 1, 1], 1.), ('basalt', [.39, .44, .48], .89),
                   ('wet shale', [.22, .26, .30], .56), ('quartz', [1, .94, .86], .94)]
    for name, color, rough in palette:
        tex = 0 if name == 'sand' else 2
        materials.append(dict(name=name, pbrMetallicRoughness=dict(
            baseColorTexture=dict(index=tex), metallicRoughnessTexture=dict(index=tex+1),
            baseColorFactor=color+[1.], roughnessFactor=rough, metallicFactor=0.)))
    if weathered_rocks:
        materials[1]["normalTexture"] = dict(index=4)
    images = [dict(uri=png_uri(p)) for p in (*surface_maps(True), *rocks)]
    uri = "data:application/octet-stream;base64," + base64.b64encode(data).decode()
    version = "OceanCoast 3" if weathered_rocks else VERSION
    doc = dict(asset=dict(version="2.0", generator=version), scene=0, scenes=[dict(nodes=[0])],
               nodes=[dict(mesh=0)], meshes=[dict(primitives=primitives)], materials=materials,
               textures=[dict(source=i) for i in range(len(images))], images=images,
               accessors=accessors, bufferViews=views, buffers=[dict(byteLength=len(data), uri=uri)])
    return json.dumps(doc, separators=(',', ':')).encode()


def stage(output, *, weathered_rocks=False):
    root = output.resolve()
    if root != ROOT:
        root.mkdir(parents=True, exist_ok=False)
        (root/'assets').mkdir()
        for name in ['project.azureproject', 'assets/coast.azurelevel',
                     'assets/coast.azurelevel.azmeta', 'assets/shore.gltf.azmeta']:
            shutil.copyfile(ROOT/name, root/name)
    path = root/'assets/shore.gltf'
    result = generate(weathered_rocks=weathered_rocks)
    if path.exists():
        if path.read_bytes() == result:
            return path
        raise ValueError(f"Choose a new staging directory to preserve {path}")
    with tempfile.TemporaryDirectory(dir=path.parent) as scratch:
        temporary = Path(scratch)/path.name
        temporary.write_bytes(result)
        temporary.rename(path)
    return path


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--weathered-rocks", action="store_true", help="使用带矿物法线和潮湿带的索引礁石网格")
    options = parser.parse_args()
    path = stage(options.stage, weathered_rocks=options.weathered_rocks)
    print(path, path.stat().st_size, hashlib.sha256(path.read_bytes()).hexdigest())
