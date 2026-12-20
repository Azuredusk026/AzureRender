"""Generate a self-contained orrery project using only the Python standard library."""

import argparse
import base64
from dataclasses import dataclass, field
import json
from math import cos, pi, radians, sin, tau
from pathlib import Path
import struct


@dataclass
class Surface:
    name: str
    color: tuple
    metallic: float
    roughness: float
    positions: list = field(default_factory=list)
    normals: list = field(default_factory=list)
    uvs: list = field(default_factory=list)
    indices: list = field(default_factory=list)

    def revolve(self, profile, center=(0, 0, 0), tilt=(0, 0), segments=96):
        """Sweep (radius, height, radial normal, vertical normal) around the y axis."""
        stride = segments + 1
        for j, (radius, height, nr, ny) in enumerate(profile):
            for i in range(stride):
                u = i / segments
                c, s = cos(u * tau), sin(u * tau)
                offset = rotate((radius * c, height, radius * s), tilt)
                self.positions.append(tuple(a + b for a, b in zip(center, offset)))
                self.normals.append(rotate((nr * c, ny, nr * s), tilt))
                self.uvs.append((u, j / (len(profile) - 1)))
                if not i or not j:
                    continue
                # Each pole contributes one triangle per segment, never a collapsed quad.
                p = len(self.positions) - 2 - stride
                if profile[j - 1][0]:
                    self.indices.extend((p, p + stride, p + 1))
                if radius:
                    self.indices.extend((p + 1, p + stride, p + stride + 1))

    def sphere(self, center, radius, steps=16):
        profile = []
        for i in range(steps + 1):
            t = pi * (i / steps - 0.5)
            r = cos(t) if 0 < i < steps else 0
            profile.append((radius * r, radius * sin(t), r, sin(t)))
        self.revolve(profile, center, segments=steps * 2)

    def ring(self, radius, tube, tilt=(0, 0), height=0):
        angles = [tau * i / 12 for i in range(13)]
        profile = [(radius + tube * cos(t), tube * sin(t), cos(t), sin(t)) for t in angles]
        self.revolve(profile, rotate((0, height, 0), tilt), tilt, segments=144)

    def dial(self, height):
        """Inlay a minute scale on the flat upper face of the base."""
        self.ring(1.19, 0.011, height=height)
        self.ring(0.85, 0.008, height=height)
        for tick in range(60):
            angle = tau * tick / 60
            start, half = (0.89, 0.018) if tick % 5 == 0 else (1.035, 0.009)
            c, s = cos(angle), sin(angle)
            p = len(self.positions)
            for radius, offset in ((start, -half), (start, half), (1.15, half), (1.15, -half)):
                self.positions.append((radius * c - offset * s, height, radius * s + offset * c))
                self.normals.append((0, 1, 0))
                self.uvs.append((radius, offset))
            self.indices.extend((p, p + 1, p + 2, p, p + 2, p + 3))


def rotate(point, tilt):
    x, y, z = point
    a, b = map(radians, tilt)
    y, z = y * cos(a) - z * sin(a), y * sin(a) + z * cos(a)
    return x * cos(b) - y * sin(b), x * sin(b) + y * cos(b), z


def orrery():
    enamel = Surface("Midnight enamel", (0.022, 0.052, 0.14), 0.36, 0.32)
    gold = Surface("Brushed brass", (0.98, 0.55, 0.17), 0.72, 0.28)
    red = Surface("Vermilion", (0.89, 0.068, 0.018), 0.21, 0.26)
    ivory = Surface("Porcelain", (0.96, 0.83, 0.66), 0.04, 0.24)
    blue = Surface("Cobalt", (0.036, 0.20, 0.95), 0.28, 0.22)
    red.sphere((0, 0, 0), 0.76, 48)
    gold.ring(0.758, 0.016, (14, -18))
    gold.ring(0.757, 0.008, (14, -18), 0.064)

    for radius, tilt, angle, surface, size in (
        (1.07, (47, -44), 10, ivory, 0.16),
        (1.46, (-27, 22), 151, blue, 0.26),
        (1.87, (24, 39), 19, ivory, 0.21),
    ):
        gold.ring(radius, 0.021, tilt)
        t = radians(angle)
        center = rotate((radius * cos(t), 0, radius * sin(t)), tilt)
        surface.sphere(center, size, 24)
        gold.sphere(tuple(-x for x in center), 0.057, 12)

    # A turned base with a rolled edge and a thin spindle.
    enamel.revolve([(0, -1.85, 0, -1), (1.28, -1.85, 0, -1), (1.34, -1.79, 1, 0),
                    (1.34, -1.57, 1, 0), (1.28, -1.51, 0, 1), (0, -1.51, 0, 1)])
    gold.ring(1.34, 0.024, height=-1.59)
    gold.ring(1.34, 0.015, height=-1.77)
    gold.dial(-1.506)
    enamel.revolve([(0.37, -1.51, 1, 0), (0.37, -1.45, 1, 0),
                    (0.32, -1.40, 0, 1), (0, -1.40, 0, 1)])
    gold.ring(0.37, 0.017, height=-1.45)
    gold.revolve([(0.055, -1.51, 1, 0), (0.055, -0.73, 1, 0)])
    gold.sphere((0, -1.39, 0), 0.14)
    return enamel, gold, red, ivory, blue


def gltf(surfaces):
    """Keep one indexed primitive per material and one embedded binary buffer."""
    data = bytearray()
    views, accessors, materials, primitives = [], [], [], []

    def attribute(values, kind, fmt, bounds=False):
        start = len(data)
        for value in values:
            data.extend(struct.pack("<" + fmt, *value))
        views.append({"buffer": 0, "byteOffset": start, "byteLength": len(data) - start})
        accessor = {"bufferView": len(views) - 1, "componentType": 5125 if fmt == "I" else 5126,
                    "count": len(values), "type": kind}
        if bounds:
            accessor.update(min=list(map(min, zip(*values))), max=list(map(max, zip(*values))))
        accessors.append(accessor)
        return len(accessors) - 1

    for surface in surfaces:
        materials.append({"name": surface.name, "pbrMetallicRoughness": {
            "baseColorFactor": [*surface.color, 1], "metallicFactor": surface.metallic,
            "roughnessFactor": surface.roughness}})
        primitives.append({"material": len(materials) - 1, "attributes": {
            "POSITION": attribute(surface.positions, "VEC3", "3f", bounds=True),
            "NORMAL": attribute(surface.normals, "VEC3", "3f"),
            "TEXCOORD_0": attribute(surface.uvs, "VEC2", "2f")},
            "indices": attribute([(i,) for i in surface.indices], "SCALAR", "I")})

    uri = "data:application/octet-stream;base64," + base64.b64encode(data).decode("ascii")
    return {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
            "nodes": [{"mesh": 0}], "meshes": [{"primitives": primitives}], "materials": materials,
            "buffers": [{"byteLength": len(data), "uri": uri}], "bufferViews": views, "accessors": accessors}


def level():
    def node(name, position):
        return {"id": name, "components": {"azure.transform": {
            "type": "azure.transform", "version": 1, "data": {"translation": position}}}}

    camera = node("camera", [0, -0.41, 6.3])
    camera["components"]["azure.camera"] = {
        "type": "azure.camera", "version": 1,
        "data": {"enabled": True, "priority": 1, "fieldOfView": 39}}
    nodes = [{"id": "orbit", "resourceId": "orrery"}, camera,
             node("key", [-3, 4, 4]), node("fill", [3, 1, 3]), node("rim", [0, 3, -2])]
    lights = [
        {"id": "key", "nodeId": "key", "color": [1, 0.86, 0.7], "intensity": 2.4, "radius": 10,
         "shape": {"type": "directional", "direction": [0.36, -0.8, -0.48]}},
        {"id": "fill", "nodeId": "fill", "color": [0.35, 0.58, 1], "intensity": 14, "radius": 9},
        {"id": "rim", "nodeId": "rim", "color": [1, 0.7, 0.4], "intensity": 30, "radius": 8},
    ]
    settings = {"schemaVersion": 20, "sceneLighting": True, "skyMode": 2,
                "skyColor": [0.019, 0.028, 0.062], "skyIntensity": 0.45,
                "stylized": False, "platform": False, "innerOutline": False,
                "silhouetteOutline": False, "bloomEnabled": False, "antiAliasing": 2,
                "exposure": 0, "contrast": 1, "saturation": 1, "toneMapping": True}
    return {"schemaVersion": 1, "id": "orbit", "sceneType": "character",
            "resources": [{"id": "orrery", "asset": "assets:/orbit.gltf"}],
            "nodes": nodes, "lights": lights, "renderSettings": settings}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New project directory")
    root = parser.parse_args().output
    if root.exists():
        parser.error(f"Project directory already exists: {root}")
    project = {"schemaVersion": 1, "id": "orbit-review", "name": "Orbit",
               "mounts": [{"name": "assets", "path": "assets"}],
               "runtime": {"schemaVersion": 1, "input": {}, "systems": []},
               "startupScene": "assets:/orbit.azurelevel"}
    root.mkdir(parents=True)
    (root / "assets").mkdir()
    for name, payload in (("assets/orbit.gltf", gltf(orrery())), ("assets/orbit.azurelevel", level()),
                          ("project.azureproject", project)):
        (root / name).write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
    print(root / "project.azureproject")


if __name__ == "__main__":
    main()
