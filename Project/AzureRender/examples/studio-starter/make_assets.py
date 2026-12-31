"""用标准库生成七号浮标的几何、骨骼动画和四段非音乐测试信号。"""
from base64 import b64encode
from collections import defaultdict
import json
from math import cos, pi, radians, sin, tau
from pathlib import Path
from random import Random
from struct import pack
import wave

ASSETS = Path(__file__).resolve().parent / "assets"
INK, NIGHT, HAZE = "101b34", "1d2b50", "3a5078"
CREAM, PEACH, CORAL, GOLD = "fff0d3", "ffbd71", "ea7045", "ffe2a5"


def material(color):
    linear = [round(((v / 255 + .055) / 1.055) ** 2.4, 6) for v in bytes.fromhex(color)]
    return {
        "name": color, "doubleSided": True,
        "pbrMetallicRoughness": {"baseColorFactor": linear + [1], "metallicFactor": 0},
        "extras": {"azureRenderMaterial": {
            "schemaVersion": 2, "class": "generic", "features": ["unlit-surface"],
            "surface": {"schemaVersion": 1, "lighting": "unlit"}
        }}
    }


class Model:
    def __init__(self):
        self.faces = defaultdict(list)
        self.data = bytearray()
        self.views, self.accessors = [], []

    def face(self, color, z, points, joint=0):
        self.faces[color].append(([(x, y, z) for x, y in points], joint))

    def box(self, color, x, y, z, w, h, r=0, joint=0, depth=0):
        # A rounded, convex outline. Duplicate the rim for the extruded shell.
        points = []
        for i, (dx, dy) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
            for j in range(5 if r else 1):
                a = (i + j / 4) * pi / 2
                points.append((x + dx * (w / 2 - r) + r * cos(a),
                               y + dy * (h / 2 - r) + r * sin(a)))
        self.face(color, z, points, joint)
        if depth:
            self.face(HAZE, z - depth, points, joint)
            for (u, v), (s, t) in zip(points, points[1:] + points[:1]):
                self.faces[HAZE].append(([(u, v, z), (s, t, z), (s, t, z-depth), (u, v, z-depth)], joint))

    def disc(self, color, x, y, z, rx, ry, joint=0):
        self.face(color, z, [(x + rx*cos(i*tau/32), y + ry*sin(i*tau/32)) for i in range(32)], joint)

    def buffer(self, rows, kind, fmt="f", bounds=False):
        while len(self.data) % 4:
            self.data.append(0)
        chunk = b"".join(pack("<" + fmt * len(row), *row) for row in rows)
        self.views.append(dict(buffer=0, byteOffset=len(self.data), byteLength=len(chunk)))
        self.data.extend(chunk)
        accessor = dict(bufferView=len(self.views)-1, componentType=5126 if fmt == "f" else 5123,
                        count=len(rows), type=kind)
        if bounds:
            accessor.update(min=list(map(min, zip(*rows))), max=list(map(max, zip(*rows))))
        self.accessors.append(accessor)
        return len(self.accessors)-1

    def write(self, path, rig=False):
        primitives = []
        for index, faces in enumerate(self.faces.values()):
            vertices, indices, joints = [], [], []
            for positions, joint in faces:
                start = len(vertices)
                vertices.extend(positions)
                joints.extend([(joint, 0, 0, 0)] * len(positions))
                for i in range(1, len(positions)-1):
                    indices.extend([(start,), (start + i,), (start + i + 1,)])
            attributes = dict(POSITION=self.buffer(vertices, "VEC3", bounds=True),
                              NORMAL=self.buffer([(0, 0, 1)] * len(vertices), "VEC3"))
            if rig:
                attributes.update(JOINTS_0=self.buffer(joints, "VEC4", "H"),
                                  WEIGHTS_0=self.buffer([(1, 0, 0, 0)] * len(vertices), "VEC4"))
            primitives.append(dict(attributes=attributes, indices=self.buffer(indices, "SCALAR", "H"),
                                   material=index, mode=4))
        document = dict(asset=dict(version="2.0", generator="Beacon 07 / 1"),
                        scene=0, scenes=[dict(nodes=[0])], nodes=[dict(name="Harbor", mesh=0)],
                        meshes=[dict(primitives=primitives)], materials=list(map(material, self.faces)),
                        bufferViews=self.views, accessors=self.accessors)
        if rig:
            self.animate(document)
        uri = "data:application/octet-stream;base64," + b64encode(self.data).decode()
        document["buffers"] = [dict(byteLength=len(self.data), uri=uri)]
        path.write_bytes((json.dumps(document, separators=(",", ":")) + "\n").encode())

    def animate(self, model):
        # Eyes pivot at the centre of the visor. Mesh coordinates are in bind space.
        identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        eyes = identity.copy()
        eyes[13] = -.22
        model["scenes"][0]["nodes"] = [0, 2]
        model["nodes"] = [dict(name="Body", children=[1]), dict(name="Eyes", translation=[0, .22, 0]),
                          dict(name="Pip", mesh=0, skin=0)]
        model["skins"] = [dict(joints=[0, 1], skeleton=0,
                               inverseBindMatrices=self.buffer([identity, eyes], "MAT4"))]
        model["animations"] = []

        def clip(name, times, target, path, values):
            keys = self.buffer([(v,) for v in times], "SCALAR", bounds=True)
            output = self.buffer(values, "VEC4" if path == "rotation" else "VEC3")
            model["animations"].append(dict(name=name, samplers=[dict(input=keys, output=output)],
                                            channels=[dict(sampler=0, target=dict(node=target, path=path))]))

        clip("Idle", [0, .8, 1.6, 2.4, 3.2], 0, "translation",
             [(0, y, 0) for y in [0, .07, 0, -.07, 0]])
        clip("Talk", [0, .23, .49, .72, 1.1], 0, "rotation",
             [(0, 0, sin(radians(a/2)), cos(radians(a/2))) for a in [0, -7, 0, 5, 0]])
        clip("React", [0, .16, .32, .45, .63, 1.4], 0, "translation",
             [(0, y, 0) for y in [0, .34, .12, .22, 0, 0]])
        clip("Blink", [0, 2.1, 2.18, 2.26, 3], 1, "scale",
             [(1, y, 1) for y in [1, 1, .13, 1, 1]])
        clip("Flash", [0, .16, .32, .48, .64], 1, "scale",
             [(1.2, y, 1) for y in [1, 1.3, .55, 1.2, 1]])


def guide():
    m = Model()
    # Antenna, chassis, flippers and a small illustrated signal emblem.
    m.box(CREAM, .37, 1.04, .01, .065, .55)
    m.disc(CORAL, .37, 1.35, .02, .146, .146)
    m.disc(GOLD, .34, 1.39, .03, .063, .063)
    m.box(CORAL, 0, -.57, .12, 1.03, .8, .3, depth=.48)
    m.box(PEACH, 0, -.52, .16, .98, .7, .26)
    m.box(INK, 0, -.66, .18, .53, .22, .09)
    for x, h in ((-.12, .06), (0, .14), (.12, .1)):
        m.box(CREAM, x, -.66, .2, .05, h)
    for sign in (-1, 1):
        m.box(CREAM, sign*.71, -.59, .02, .24, .49, .11, depth=.28)
        m.box(PEACH, sign*.96, .22, .11, .26, .56, .12, depth=.32)
        m.box(CORAL, sign*1.04, .22, .13, .081, .37, .04)
    m.box("b5b9d4", 0, .16, .24, 1.88, 1.26, .51, depth=.65)
    m.box(CREAM, 0, .22, .27, 1.88, 1.24, .5)
    m.box(HAZE, 0, .22, .31, 1.58, .92, .39)
    m.box(INK, 0, .19, .33, 1.58, .86, .38)
    for sign in (-1, 1):
        m.box(GOLD, sign*.29, .22, .36, .14, .34, .069, joint=1)
        m.box(CORAL, sign*.49, .03, .35, .12, .046, .02)
    m.box(CREAM, 0, .055, .36, .135, .045, .02)
    return m


def harbor():
    m, rng = Model(), Random(7)
    m.box(NIGHT, 0, 0, 0, 32, 10)
    for _ in range(58):
        x, y = rng.uniform(-7.5, 7.5), rng.uniform(.32, 3.56)
        r = rng.choice([.012, .018, .025])
        m.box("7893bc", x, y, .01, r, r)
    for x, y in ((-4, 1.57), (-2, 2.44), (1.62, 1.48), (2.52, 2.96), (5.2, .98)):
        m.box(GOLD, x, y, .02, .14, .022)
        m.box(GOLD, x, y, .02, .022, .19)
    m.disc("263961", 3.29, 1.49, .03, 1, 1)
    m.disc("34496d", 3.29, 1.49, .04, .79, .79)
    m.disc(GOLD, 3.29, 1.49, .05, .6, .6)
    for x, y, width in [(-2.9, 1, .8), (-2.2, 1.15, .4), (3.77, 1.1, 1.35), (4.3, 1.24, .63)]:
        m.box(HAZE, x, y, .06, width, .06, .025)
    # Distant headlands, a lighthouse and the waiting boat.
    for i in range(-8, 9):
        m.face(HAZE, .1, [(i-1.5, -.55), (i+1.5, -.55), (i, rng.uniform(-.25, .42))])
    m.face(INK, .12, [(-7, -.56), (-1.5, -.56), (-3.78, -.06), (-5.48, .02), (-7, .37)])
    m.face(CREAM, .14, [(-4.68, -.18), (-4.2, -.18), (-4.31, .83), (-4.57, .83)])
    m.box(CORAL, -4.44, .48, .15, .34, .2)
    m.box(INK, -4.44, .87, .17, .5, .1)
    m.box(PEACH, -4.44, 1.02, .18, .31, .2)
    m.face(CORAL, .19, [(-4.71, 1.12), (-4.17, 1.12), (-4.44, 1.33)])
    m.box("283c63", 0, -2.4, .2, 32, 3.78)
    for _ in range(86):
        x, y = rng.uniform(-7, 7), rng.uniform(-3, -.54)
        color = PEACH if abs(x-3.29) < .38 and y > -1.6 else HAZE
        m.box(color, x, y, .22, rng.uniform(.13, .74), .022)
    for i in range(5):
        m.box(GOLD, 3.29 + .07*(-1)**i, -.57 - .14*i, .23, .68-.11*i, .024)
    m.face(INK, .25, [(1.92, -.69), (2.6, -.69), (2.78, -.48), (1.81, -.48)])
    m.box(CREAM, 2.29, -.38, .28, .42, .18)
    m.box(PEACH, 2.29, -.22, .29, .035, .24)
    m.disc(GOLD, 2.29, -.08, .3, .05, .05)
    m.disc(INK, 0, -.64, .31, .62, .065)
    return m


def lights():
    # The two narrative exits reveal different landmarks in the same view.
    shore, sky = Model(), Model()
    for side in (-1, 1):
        x = -4.44 + side * .18
        for i in range(3):
            start = x + side * (.13 + .34*i)
            shore.box(GOLD, start, 1.02, .02, .24, .04)
        for slope in (-1, 1):
            shore.face(PEACH, .01, [(x, 1.02 + slope*.07),
                                   (x + side*1.18, 1.02 + slope*.32),
                                   (x + side*1.18, 1.02 + slope*.40)])
    shore.box(CREAM, -4.44, 1.02, .03, .32, .2)
    for i in range(4):
        shore.box(PEACH, -4.44 + .04*(-1)**i, -.59-.12*i, .04, .6-.1*i, .03)
    for x, y, length in [(1.5, 2.1, 1.2), (2.2, 1.5, .65), (-2.7, 1.7, .88)]:
        sky.face(PEACH, .01, [(x, y-.045), (x + length, y + length*.6), (x, y+.045)])
        sky.disc(CREAM, x, y, .02, .065, .065)
    shore.write(ASSETS / "lamp.gltf")
    sky.write(ASSETS / "meteors.gltf")


def waveforms():
    rate = 16000
    noise = Random(11)
    # Seamless test carriers on the two beds, gated chirp and contact pulse on the one-shots.
    probes = {
        "bgm": (.5, lambda t: .12 * sin(tau*120*t) * (.75 + .25*cos(tau*2*t))),
        "ambient": (.75, lambda t: .046 * noise.uniform(-1, 1) * sin(pi*t/.75)**2),
        "voice": (.28, lambda t: .35 * sin(tau*(365*t + 440*t*t)) * sin(pi*t/.28)**2),
        "sfx": (.10, lambda t: .35 * sin(tau*860*t) * sin(pi*t/.1)**4),
    }
    for name, (duration, signal) in probes.items():
        with wave.open(str(ASSETS / (name + ".wav")), "wb") as audio:
            audio.setparams((1, 2, rate, 0, "NONE", ""))
            samples = [round(32767 * signal(i/rate)) for i in range(round(rate * duration))]
            audio.writeframes(pack(f"<{len(samples)}h", *samples))


if __name__ == "__main__":
    guide().write(ASSETS / "pip.gltf", rig=True)
    harbor().write(ASSETS / "harbor.gltf")
    lights()
    waveforms()
