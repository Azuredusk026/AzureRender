"""Generate a procedural Unity lighting fixture, with no editor or proprietary assets."""

import argparse
import hashlib
import math
from pathlib import Path
import shutil
import struct

import numpy as np
from PIL import Image
import yaml


SOURCE = Path(__file__).resolve().parents[1] / "fixture/Assets"
HEADER = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"


def block(kind, file_id, name, properties):
    text = yaml.safe_dump({name: properties}, sort_keys=False, width=128)
    return f"--- !u!{kind} &{file_id}\n{text}"


def write(root, name, data, file_id):
    path = root / name
    path.write_text(HEADER + data, encoding="utf-8", newline="\n")
    guid = hashlib.sha256(("studio/" + name).encode()).hexdigest()[:32]
    (root / (name + ".meta")).write_text(f"fileFormatVersion: 2\nguid: {guid}\n", encoding="ascii")
    return dict(fileID=file_id, guid=guid, type=2)


def material(root, name, color, metal=0, gloss=.5, alpha=1, emission=None):
    rgba = dict(zip("rgba", (*color, alpha)))
    colors = [{"_BaseColor": rgba}]
    if emission:
        colors.append({"_EmissionColor": dict(zip("rgba", (*emission, 1)))})
    values = {"m_Colors": colors, "m_Floats": [
        {"_Metallic": metal}, {"_Smoothness": gloss}, {"_Surface": int(alpha < 1)}, {"_Cull": 2}]}
    return write(root, name + ".mat", block(21, 2100000, "Material", {
        "m_Name": name, "m_SavedProperties": values}), 2100000)


class Geometry:
    """Batch by surface so each Unity submesh tests a different material slot."""

    def __init__(self):
        self.vertices = bytearray()
        self.faces = {}

    def quad(self, slot, corners, normals, uv):
        first = len(self.vertices) // 40
        for p, n, t in zip(corners, normals, uv):
            self.vertices += struct.pack("<10f", *p, *n, *t, *t)
        a, b, c, _ = corners
        index = [0, 1, 2, 0, 2, 3]
        if np.dot(np.cross(b - a, c - a), normals[0]) < 0:
            index = [0, 2, 1, 0, 3, 2]
        self.faces.setdefault(slot, []).extend(first + i for i in index)

    def box(self, slot, center, size):
        for axis in range(3):
            for sign in [-1, 1]:
                n = np.eye(3)[axis] * sign
                a, b = np.roll(abs(n), 1), np.roll(abs(n), 2)
                corners = [center + np.multiply(size, n + i*a + j*b)*.5
                           for i, j in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
                self.quad(slot, corners, [n]*4, [(0, 0), (1, 0), (1, 1), (0, 1)])

    def orb(self, slot, center, radius):
        def normal(u, v):
            polar, az = (.5-v)*math.pi, math.tau*u
            return np.array((math.cos(az)*math.cos(polar), math.sin(polar), math.sin(az)*math.cos(polar)))
        for i in range(32):
            for j in range(16):
                uv = [((i+x)/32, (j+y)/16) for x, y in [(0, 0), (1, 0), (1, 1), (0, 1)]]
                normals = [normal(*p) for p in uv]
                self.quad(slot, [center + radius*n for n in normals], normals, uv)

    def renderable(self, root, name, number, palette, baked=False):
        submeshes, indices = [], bytearray()
        for faces in self.faces.values():
            submeshes.append(dict(firstByte=len(indices), indexCount=len(faces), topology=0, baseVertex=0))
            indices.extend(struct.pack(f"<{len(faces)}H", *faces))
        channels = [dict(stream=0, offset=p, format=0, dimension=d)
                    for p, d in [(0, 3), (12, 3), (0, 0), (0, 0), (24, 2), (32, 2)]]
        mesh = dict(serializedVersion=10, m_Name=name, m_SubMeshes=submeshes, m_IndexFormat=0,
                    m_IndexBuffer=indices.hex(), m_VertexData=dict(m_VertexCount=len(self.vertices)//40,
                    m_Channels=channels, _typelessdata=self.vertices.hex()))
        asset = write(root, name + ".asset", block(43, 4300000, "Mesh", mesh), 4300000)
        renderer = dict(m_Enabled=1, m_Materials=[palette[s] for s in self.faces])
        if baked:
            renderer.update(m_LightmapIndex=0, m_LightmapTilingOffset=dict(x=.8, y=.75, z=.08, w=.2))
        return entity(number, name, (0, 0, 0), [(33, "MeshFilter", dict(m_Mesh=asset)),
                                                 (23, "MeshRenderer", renderer)])


def entity(n, name, pos, components):
    props = dict(m_Name=name, m_IsActive=1,
                 m_Component=[{"component": {"fileID": n+i+1}} for i in range(len(components)+1)])
    data = block(1, n, "GameObject", props)
    data += block(4, n+1, "Transform", dict(m_GameObject={"fileID": n}, m_Father={"fileID": 0},
                  m_LocalPosition=dict(zip("xyz", pos)), m_LocalRotation=dict(x=0, y=0, z=0, w=1),
                  m_LocalScale=dict(x=1, y=1, z=1), m_Children=[]))
    for i, (kind, label, extra) in enumerate(components):
        data += block(kind, n+i+2, label, dict(m_GameObject={"fileID": n}, **extra))
    return data


def exposure_zone(root):
    def identity(package, name):
        universal = package == "Universal"
        return f"Unity.RenderPipelines.{package}.Runtime::UnityEngine.Rendering." + (
            "Universal." if universal else "") + name

    profile = block(114, 11400000, "MonoBehaviour", {
        "m_EditorClassIdentifier": identity("Core", "VolumeProfile"),
        "components": [{"fileID": 2}, {"fileID": 3}]})
    profile += block(114, 2, "MonoBehaviour", {
        "m_EditorClassIdentifier": identity("Universal", "ColorAdjustments"),
        "postExposure": {"m_OverrideState": 1, "m_Value": -1.75}})
    profile += block(114, 3, "MonoBehaviour", {
        "m_EditorClassIdentifier": identity("Universal", "WhiteBalance"),
        "temperature": {"m_OverrideState": 1, "m_Value": -30}})
    asset = write(root, "Zone.asset", profile, 11400000)
    return entity(310, "Exposure zone", (0, .25, -5.9), [
        (65, "BoxCollider", {"m_Size": {"x": 1, "y": 4, "z": 2}, "m_IsTrigger": 1}),
        (114, "MonoBehaviour", {
            "m_EditorClassIdentifier": identity("Core", "Volume"), "isGlobal": 0,
            "sharedProfile": asset, "weight": 1, "priority": 10, "blendDistance": 2})])


def calibration_probes(root):
    """Two overlapping boxes. The left capture sees +Y at the +X wall."""
    result = ""
    for i, x in enumerate((-1, 1)):
        name = "ProbeLeft" if i == 0 else "ProbeRight"
        texture = root / (name + ".png")
        guid = hashlib.sha256(name.encode()).hexdigest()[:32]
        faces = np.zeros((32, 6, 32, 3), np.uint8)
        faces[:, :, :, i * 2] = 255
        if not i:
            faces[:, 2] = (0, 255, 0)
        Image.fromarray(faces.reshape(32, 6 * 32, 3)).save(texture)
        texture.with_suffix(".png.meta").write_text(
            f"fileFormatVersion: 2\nguid: {guid}\nTextureImporter:\n  textureShape: 2\n", encoding="ascii")
        shift = 0 if i else 2.25
        result += entity(340 + i*10, name, (x, -shift, 0), [(215, "ReflectionProbe", {
            "m_Enabled": 1, "m_Mode": 0, "m_Importance": 2-i, "m_BlendDistance": .5,
            "m_BoxSize": dict(x=3, y=6, z=4), "m_BoxOffset": dict(x=0, y=shift, z=0),
            "m_BoxProjection": 1, "m_IntensityMultiplier": 1,
            "m_BakedTexture": dict(fileID=8900000, guid=guid, type=3)})])
    return result


def generate(project):
    root = project / "Assets"
    root.mkdir(parents=True)
    for stem in ("Baked.png", "Grade.png", "Sky.png", "Radiance.asset", "Evening.asset"):
        for path in (stem, stem + ".meta"):
            shutil.copyfile(SOURCE / path, root / path)
    gallery = (SOURCE / "Gallery.unity").read_text(encoding="utf-8")
    lighting = gallery[gallery.index("--- !u!1 &30\n"):]
    palette = {
        "tile": material(root, "Ceramic", (.67, .62, .54), gloss=.26),
        "slate": material(root, "Slate", (.075, .12, .23), gloss=.29),
        "copper": material(root, "Copper", (.9, .36, .12), .72, .74),
        "porcelain": material(root, "Porcelain", (.93, .89, .83), .05, .71),
        "lacquer": material(root, "Lacquer", (.66, .065, .038), .18, .84),
        "pane": material(root, "Blue glass", (.24, .55, .84), .04, .95, .3),
        "strip": material(root, "Strip", (.7, .6, .3), emission=(2.4, 1.35, .46))}
    shell, trim, samples, glass = [Geometry() for _ in range(4)]
    shell.box("tile", (0, -1.3, .9), (12, .2, 7))
    shell.box("slate", (0, .5, 2.4), (12, 6, .18))
    for i in range(-6, 7):
        shell.box("tile", (.53*i, .3, 2.24), (.51, 2.96, .1))
    for x in (-3.5, 3.5):
        shell.box("slate", (x, .3, 1.32), (.26, 4.8, 2.2))
        trim.box("strip", (x, .45, .2), (.065, 2.5, .025))
    for i, slot in enumerate(("porcelain", "copper", "lacquer")):
        x = (i-1)*1.61
        top = -.55 + .36*(i % 2)
        shell.box("slate", (x, (top-1.2)/2, .26), (1.36, top+1.2, 1.36))
        trim.box("copper", (x, top, .26), (1.38, .055, 1.38))
        trim.box("strip", (x, top-.11, -.427), (.52, .025, .015))
        samples.orb(slot, (x, top+.578, .26), .55)
    glass.box("pane", (2.14, -.09, -.54), (.83, 1.94, .055))
    trim.box("strip", (0, 1.32, 2.15), (5.9, .06, .075))
    data = lighting + shell.renderable(root, "Shell", 210, palette, True)
    data += trim.renderable(root, "Light bars", 220, palette)
    data += samples.renderable(root, "BRDF", 230, palette)
    data += glass.renderable(root, "Glazing", 240, palette)
    data += entity(10, "Camera", (0, .25, -5.9), [(20, "Camera", {
        "m_Enabled": 1, "field of view": 39, "near clip plane": .05, "far clip plane": 80})])
    for name, key, fill, power in [
        ("Morning", (1, .6, .34), (.27, .55, 1), 11),
        ("Day", (1, .95, .89), (.73, .85, 1), 17),
        ("Dusk", (.22, .36, .95), (1, .37, .17), 6)]:
        scene = data + block(104, 100, "RenderSettings", {
            "m_AmbientSkyColor": dict(zip("rgba", (*fill, 1))), "m_AmbientIntensity": .23})
        for n, where, color, energy in [(20, (-2.2, 1.65, -1.4), key, power), (50, (2, .8, -1), fill, 7)]:
            scene += entity(n, f"Light {n}", where, [(108, "Light", dict(
                m_Enabled=1, m_Type=2, m_Intensity=energy, m_Range=7, m_Color=dict(zip("rgba", (*color, 1)))))])
        write(root, name + ".unity", scene, 0)
        if name == "Day":
            write(root, "Spatial.unity", scene + exposure_zone(root), 0)
            single = scene[scene.index("--- !u!215 &33\n"):scene.index("--- !u!157 &34\n")]
            write(root, "Probes.unity", scene.replace(single, calibration_probes(root)), 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="A new project folder under a managed test run")
    generate(parser.parse_args().directory)
