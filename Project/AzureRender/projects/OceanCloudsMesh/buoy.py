"""生成海洋浮标的共享 glTF。剖面以米为单位，从底端向顶端排列。"""

import argparse
import base64
import hashlib
import io
import json
from pathlib import Path

import numpy as np
from PIL import Image


MODEL = Path(__file__).resolve().parent / "assets/navigation-buoy.gltf"
VERSION = "AzureRender navigation buoy 2"
SEED = 7038
SIZE = 2048
EYE = (0, -1.15, 0)
# 每条带横向周期连续。纵向留出边界，避免远处 mip 读到相邻材质。
STRIPS = {
    "rubber": (0, 640, 32), "skirt": (640, 1152, 32), "tower": (1152, 1536, 32),
    "tape": (1536, 1728, 24), "lens": (1728, 1856, 24),
    "graphite": (1856, 1952, 24), "steel": (1952, SIZE, 24),
}
RUBBER = [
    (0, -1), (.80, -.906), (.85, -.9), (1.01, -.79), (1.128, -.66), (1.19, -.55),
    (1.234, -.44), (1.258, -.34), (1.267, -.25), (1.27, -.15), (1.269, -.08),
    (1.253, .08), (1.25, .13), (1.238, .16), (1.215, .174), (1.220, .188),
    (1.248, .217), (1.255, .252), (1.252, .28), (1.238, .30), (1.207, .312),
    (1.208, .326), (1.232, .345), (1.238, .375), (1.23, .402), (1.206, .424),
    (1.17, .436), (1.134, .4365),
]
SKIRT = [
    (1.134, .4365), (1.134, .465), (1.124, .49), (1.096, .515), (1.032, .56),
    (.98, .60), (.746, .78), (.728, .797), (.718, .815), (.451, 1.55),
]
TOWER = [(.361, 1.75), (.301, 2.30)]


def arc(profile):
    distance = np.linalg.norm(np.diff(profile, axis=0), axis=1)
    return np.r_[0, distance.cumsum()] / distance.sum()


def unit(v):
    return v / np.linalg.norm(v, axis=-1, keepdims=True)


def turn(strip, profile, segments=96, *, center=(0, 0, 0), axis=(0, 1, 0),
         u_span=1., faceted=False):
    """旋转剖面，切线沿经度，V 轴沿剖面向下。六角件各面保留独立切线。"""
    up = unit(np.asarray(axis))
    front = unit(np.cross((1, 0, 0), up))
    right = np.cross(up, front)
    u = np.arange(segments + 1) / segments
    edges = np.arange(segments)
    if faceted:
        u = u[(edges[:, None] + [0, 1]).ravel()]
        edges *= 2

    def radial(t):
        angle = 2 * np.pi * (t % 1)[:, None]
        return -np.sin(angle) * right - np.cos(angle) * front

    radii = radial(u)
    if faceted:
        face = np.repeat(radial((np.arange(segments) + .5) / segments), 2, axis=0)
    else:
        face = radii
    slopes = unit(np.diff(profile, axis=0))
    start, end = slopes[0], slopes[-1]
    if profile[0] == profile[-1]:
        start = end = unit(start + end)
    dr, dy = np.vstack([start, unit(slopes[:-1] + slopes[1:]), end]).T
    radius, height = np.asarray(profile).T
    pos = center + radius[:, None, None] * radii + height[:, None, None] * up
    normal = dy[:, None, None] * face - dr[:, None, None] * up
    poles = radius == 0
    normal[poles] = -np.sign(dr[poles, None, None]) * up
    tangent = np.broadcast_to(np.cross(up, face), pos.shape)
    first, last, pad = STRIPS[strip]
    rows = last - pad - arc(profile) * (last - first - 2 * pad)
    uv = np.stack(np.meshgrid(u * u_span, rows / SIZE), axis=-1)
    count = len(u)
    lower = np.arange(len(profile) - 1)
    i = lower[:, None] * count + edges
    # 在极点仅保留扇形的一侧，避免零面积三角形。
    a = i[~poles[:-1]].reshape(-1, 1) + [0, 1, count]
    b = i[~poles[1:]].reshape(-1, 1) + [1, count + 1, count]
    faces = np.vstack((a, b))
    indices, inverse = np.unique(faces.ravel(), return_inverse=True)

    def flat(x):
        return x.reshape(-1, x.shape[-1])[indices]

    return flat(pos), flat(normal), np.c_[flat(tangent), -np.ones(len(indices))], flat(uv), inverse


def hull():
    yield turn("rubber", RUBBER)
    yield turn("skirt", SKIRT)
    yield turn("tape", [(.451, 1.55), (.455, 1.554), (.454, 1.562), (.369, 1.748), (.361, 1.75)])
    yield turn("tower", TOWER)
    yield turn("tape", [(.301, 2.30), (.305, 2.304), (.304, 2.31), (.26, 2.446), (.253, 2.45)])

    # 灯罩压环、七道菲涅尔棱、护杆和折边顶盖。
    yield turn("graphite", [(.253, 2.45), (.266, 2.45), (.272, 2.456), (.272, 2.477),
                            (.268, 2.482), (.236, 2.482)])
    lens = []
    for i in range(7):
        y = 2.482 + i * .034
        r = .236 - i * .0115
        lens.extend([(r, y), (r + .004, y + .003), (r + .003, y + .008),
                     (r - .0115, y + .032)])
    lens.append((.1555, 2.72))
    yield turn("lens", lens)
    yield turn("graphite", [(.1555, 2.72), (.188, 2.72), (.192, 2.727),
                            (.192, 2.751), (.204, 2.76), (.206, 2.775), (.202, 2.782),
                            (.03, 2.898), (.012, 2.906), (0, 2.91)])


def parts():
    yield from hull()
    for theta in np.arange(6) * np.pi / 3 + np.pi / 6:
        direction = np.array([np.sin(theta), 0, np.cos(theta)])
        yield turn("graphite", [(.009, 0), (.009, .265)], 10, center=direction * .259 + [0, 2.47, 0],
                   axis=[0, .254, 0] - .084 * direction, u_span=.03)

    # 底部压盘及吊耳。耳环位于 XY 平面，首个链环可沿 YZ 平面穿入。
    yield turn("steel", [(0, -1.055), (.273, -1.055), (.289, -1.055), (.302, -1.05), (.313, -1.037),
                         (.313, -.954), (.296, -.948), (0, -.948)], 64, u_span=.5)
    torus = [(.144 + .034 * np.cos(t), .034 * np.sin(t)) for t in np.arange(16) * np.pi / 8]
    yield turn("steel", torus + [torus[0]], 48, center=EYE, axis=(0, 0, 1), u_span=.28)

    # 上侧的垫片贴合斜肩，下侧六角件沿吊耳压盘向下。
    for count, radius, height, angle in ((20, 1.052, .546, .61), (8, .236, -1.055, np.pi)):
        for theta in 2 * np.pi * (np.arange(count) + .5) / count:
            direction = np.array([np.sin(theta), 0, np.cos(theta)])
            center = direction * radius + [0, height, 0]
            axis = [0, np.cos(angle), 0] + direction * np.sin(angle)
            yield turn("graphite", [(.033, -.01), (.033, .004), (.03, .007), (.028, .007), (0, .007)],
                       16, center=center, axis=axis, u_span=.08)
            yield turn("steel", [(.024, .006), (.024, .023), (.021, .026), (.019, .026), (0, .026)],
                       6, center=center, axis=axis, u_span=.06, faceted=True)


def mesh():
    positions, normals, tangents, coords, faces = zip(*parts())
    offsets = np.cumsum([0] + [len(p) for p in positions[:-1]])
    indices = np.concatenate([f + start for f, start in zip(faces, offsets)])
    if indices.max() >= 65535:
        raise ValueError("浮标超出 16 位索引范围")
    return (np.concatenate(positions), np.concatenate(normals), np.concatenate(tangents),
            np.concatenate(coords), indices)


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def noise(rng, width, height, nx, ny):
    """跨经线接缝连续的二维值噪声。"""
    x = (np.arange(width, dtype=np.float32) + .5) * (nx / width)
    y = (np.arange(height, dtype=np.float32) + .5) * (ny / height)
    i, j = x.astype(np.int32), y.astype(np.int32)
    tx, ty = smooth(0, 1, x % 1), smooth(0, 1, y % 1)[:, None]
    grid = rng.standard_normal((ny + 1, nx), dtype=np.float32)
    rows = grid[:, i] * (1 - tx) + grid[:, (i + 1) % nx] * tx
    return rows[j] * (1 - ty) + rows[j + 1] * ty


def stencil(u, v):
    """朝向 +Z 的白色航标号。锥体半径变化时保持笔画等宽。"""
    x = (u - .5) * 2 * np.pi * (.301 + .060 * v)
    y = (v - .5) * .55
    dx, dy = abs(x + .077), abs(y)
    zero = np.maximum(np.maximum(dx - .062, dy - .107), (dx + dy - .148) * .707)
    ring = smooth(-.001, .001, -zero) * smooth(-.031, -.029, zero) * smooth(.004, .006, dy)
    top = np.maximum(abs(x - .077) - .061, abs(y + .091) - .016)
    slash = np.maximum(abs(x - .088 + .40 * y) - .017, abs(y - .012) - .095)
    seven = smooth(-.001, .001, -np.minimum(top, slash)) * smooth(.004, .006, abs(y + .01))
    return np.maximum(ring, seven)


def surface(strip, rng):
    first, last, pad = STRIPS[strip]
    h = last - first - 2 * pad
    u = (np.arange(SIZE, dtype=np.float32)[None, :] + .5) / SIZE
    v = (np.arange(h, dtype=np.float32)[:, None] + .5) / h
    broad = noise(rng, SIZE, h, 18, 6)
    streak = noise(rng, SIZE, h, 183, 4)
    fine = noise(rng, SIZE, h, 249, h // 7)
    grain = np.tile(noise(rng, 256, 64, 128, 32), ((h + 63) // 64, 8))[:h]
    # 微观压纹周期复用。磨损、漆面变色及焊缝仍按整圈生成。
    peel = np.tile(noise(np.random.default_rng(SEED + first), 256, h, 31, h // 7), (1, 8))
    flecks = fine + .45 * grain + .54 * broad
    edge = np.minimum(v, 1 - v)
    shade = 2 * broad + 2 * streak + fine
    if strip in ("skirt", "tower"):
        # 环焊缝的熔池呈短弧形，掉漆集中在焊趾、下缘和板材接头。
        skirt = strip == "skirt"
        seam = 1 - arc(SKIRT)[8] if skirt else .058
        weld_y = (v - seam) * h + .55 * fine + .45 * broad
        bead = np.exp(-.16 * weld_y**2) * (.83 + .17 * np.cos(2 * np.pi * 247 * u + .24 * weld_y**2))
        joint = np.exp(-((abs(u - .50) - .25) * SIZE / 1.6)**2)
        rim = np.exp(-edge * 26) + np.exp(-abs(weld_y) / 6) + joint * .5
        chip = smooth(3.1, 3.6, flecks + rim * 2.5)
        rust = smooth(1.55, 2.4, .6 * streak + .4 * fine + rim * 2)
        number = 0 if skirt else stencil(u, v) * (1 - smooth(2.3, 2.9, flecks))
        color = [235, 49, 29] + (shade - 13 * rust - 9 * joint)[..., None]
        color += np.asarray(number)[..., None] * [7, 189, 192]
        color += chip[..., None] * ([150, 139, 120] - color)
        rough = 97 + 8 * streak + 5 * peel + 24 * rust + 13 * chip + 14 * number
        metal = 28 + 149 * chip
        relief = .125 * grain + .165 * peel + 1.18 * bead - .46 * joint - .46 * chip + .14 * number
    elif strip == "rubber":
        y = np.interp(1 - v, arc(RUBBER), np.array(RUBBER)[:, 1]).astype(np.float32)
        wet = smooth(-.30, .23, -y + .034 * broad + .015 * fine)
        growth = wet * smooth(1.66, 2.75, flecks + .37 * streak)
        mold = np.exp(-(np.sin(16 * np.pi * u) * 18)**2)
        scuff = smooth(1.6, 2.1, noise(rng, SIZE, h, 51, h // 2) + .36 * grain)
        color = [40, 50, 53] + (shade * .6 - 10 * wet + 13 * scuff - 6 * mold)[..., None]
        color += growth[..., None] * [45, 32, 13]
        rough, metal = 112 - 38 * wet + 13 * scuff + 12 * peel + 41 * growth, 5
        relief = .11 * grain + .21 * peel + .48 * growth - .31 * mold - .21 * scuff
    elif strip == "tape":
        prism = np.cos(2 * np.pi * 228 * u) * np.cos(2 * np.pi * 19 * v)
        join = np.exp(-(np.sin(6 * np.pi * u) * 35)**2)
        color = [247, 242, 229] + (shade + 4 * prism - 27 * join - 16 * np.exp(-edge * 48))[..., None]
        rough, metal = 86 + 11 * prism + 6 * fine, 31
        relief = .15 * prism + .035 * grain - .35 * join
    elif strip == "lens":
        groove = np.cos(2 * np.pi * 7 * v)
        flute = np.cos(2 * np.pi * 146 * u)
        color = [251, 182, 39] + (17 * groove + 8 * flute + 1.6 * broad)[..., None]
        rough, metal = 55 + 7 * groove + 3 * fine, 8
        relief = .16 * flute + .27 * groove
    else:
        steel = strip == "steel"
        brush = noise(rng, SIZE, h, 32, h)
        tarnish = smooth(1.25, 2.35, flecks)
        color = [157, 162, 161] if steel else [65, 73, 77]
        color = color + (shade + 5 * brush - 25 * tarnish)[..., None]
        rough, metal = 99 + 14 * brush + 27 * tarnish, (190 if steel else 123) - 64 * tarnish
        relief = .07 * brush + .044 * grain - .16 * tarnish

    # 对高度按纹素做中心差分。法线是线性正 Y，底色在 sRGB 中编码。
    du = (np.roll(relief, -1, axis=1) - np.roll(relief, 1, axis=1)) * .5
    dv = np.gradient(relief, axis=0)
    normal = unit(np.stack([-du, -dv, np.ones_like(du)], axis=-1))
    packed = np.stack(np.broadcast_arrays(255, 2 * np.rint(rough / 2), metal), axis=-1)
    for data in (color, (normal + 1) * 127.5, packed):
        pixels = np.clip(np.rint(data), 0, 255).astype(np.uint8)
        yield np.pad(pixels, ((pad, pad), (0, 0), (0, 0)), mode="edge")


def texture(image, name):
    data = io.BytesIO()
    Image.fromarray(image).save(data, format="PNG", compress_level=7)
    return dict(name=name, uri="data:image/png;base64," + base64.b64encode(data.getvalue()).decode())


def images():
    rng = np.random.default_rng(SEED)
    maps = zip(*(surface(strip, rng) for strip in STRIPS))
    images = [texture(np.concatenate(pixels), name)
              for pixels, name in zip(maps, ("Base color", "Normal", "Metallic roughness"))]
    glow = np.zeros((256, 256, 3), dtype=np.uint8)
    start, end, _ = STRIPS["lens"]
    glow[start // 8:end // 8] = [255, 182, 42]
    images.append(texture(glow, "Lantern"))
    return images


def generate():
    position, normal, tangent, uv, indices = mesh()
    data = bytearray()
    views, accessors = [], []

    def accessor(array, kind):
        slot = len(views)
        scalar = kind == "SCALAR"
        values = np.asarray(array, dtype="<u2" if scalar else "<f4")
        views.append(dict(buffer=0, byteOffset=len(data), byteLength=values.nbytes,
                          target=34963 if scalar else 34962))
        data.extend(values.tobytes())
        entry = dict(bufferView=slot, count=len(values), type=kind, componentType=5123 if scalar else 5126)
        if slot == 0:
            entry.update(min=values.min(axis=0).tolist(), max=values.max(axis=0).tolist())
        accessors.append(entry)
        return slot

    attributes = dict(POSITION=accessor(position, "VEC3"), NORMAL=accessor(normal, "VEC3"),
                      TANGENT=accessor(tangent, "VEC4"), TEXCOORD_0=accessor(uv, "VEC2"))
    primitive = dict(attributes=attributes, indices=accessor(indices, "SCALAR"), material=0)
    uri = "data:application/octet-stream;base64," + base64.b64encode(data).decode()
    pbr = dict(baseColorTexture=dict(index=0), metallicRoughnessTexture=dict(index=2))
    material = dict(name="Navigation buoy 07", pbrMetallicRoughness=pbr, normalTexture=dict(index=1),
                    emissiveTexture=dict(index=3), emissiveFactor=[.38, .38, .38])
    return dict(asset=dict(version="2.0", generator=VERSION), scene=0, scenes=[dict(nodes=[0])],
                nodes=[dict(mesh=0)], meshes=[dict(primitives=[primitive])], materials=[material],
                samplers=[dict(minFilter=9987, magFilter=9729, wrapS=10497, wrapT=33071)],
                textures=[dict(source=i, sampler=0) for i in range(4)], images=images(), accessors=accessors,
                bufferViews=views, buffers=[dict(byteLength=len(data), uri=uri)])


def flat_variant(doc):
    """仅换法线像素，保留同一套材质输入、照明特性和网格。"""
    source = doc["textures"][doc["materials"][0]["normalTexture"]["index"]]["source"]
    maps = doc["images"].copy()
    pixels = np.empty((SIZE, SIZE, 3), dtype=np.uint8)
    pixels[:] = [128, 128, 255]
    maps[source] = texture(pixels, maps[source]["name"])
    return dict(doc, images=maps)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=MODEL)
    parser.add_argument("--flat-normal", action="store_true", help="从正式模型生成平法线对照，需指定其他输出路径")
    args = parser.parse_args()
    if args.flat_normal and args.output.resolve() == MODEL:
        parser.error("平法线对照需要独立的 --output 路径")
    model = flat_variant(json.loads(MODEL.read_bytes())) if args.flat_normal else generate()
    data = json.dumps(model, separators=(",", ":")).encode() + b"\n"
    args.output.write_bytes(data)
    print(args.output, len(data), hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    main()
