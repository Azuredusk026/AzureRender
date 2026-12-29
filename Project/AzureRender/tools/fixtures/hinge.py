"""Build the rigid hinge model used in animation and replay checks."""
import base64
from copy import deepcopy
import math
from pathlib import Path
import struct

from project_data import read, save


ENGINE = Path(__file__).resolve().parents[2]
TEMPLATE = ENGINE / "assets_public/scene_inspector"
AXIS = (0, 0, 1)
KEYS = (0, .36, .72)
ANGLES = (-12, 96, 68)
ORIGIN = (.15, -.16, -.65)
HINGE = (0, -.12, 0)
ARM = (.39, 0, 0)
TIP = (.82, 0, .04)
BASE = (0, -.46, 0)
TRIGGERS = (8, 45)
FPS = 30
FRAMES = 77


def component(kind, **values):
    return {"type": kind, "version": 1, "data": values}


def quaternion(degrees):
    angle = math.radians(degrees) * .5
    return [*(math.sin(angle)*value for value in AXIS), math.cos(angle)]


def make_asset(cube, output):
    model = read(cube)
    buffer = bytearray()

    def accessor(values, kind):
        offset = len(buffer)
        for row in values:
            buffer.extend(struct.pack("<" + "f"*len(row), *row))
        view = len(model["bufferViews"])
        model["bufferViews"].append(dict(buffer=len(model["buffers"]), byteOffset=offset, byteLength=len(buffer)-offset))
        index = len(model["accessors"])
        model["accessors"].append(dict(bufferView=view, componentType=5126, count=len(values), type=kind,
            min=list(map(min, zip(*values))), max=list(map(max, zip(*values)))))
        return index

    mesh = model["meshes"][0]
    model["materials"] = []
    model["meshes"] = []
    for name, color in (("base", [.24,.31,.39,1]), ("arm", [.81,.46,.12,1]), ("tip", [.94,.15,.07,1])):
        part = deepcopy(mesh)
        part["name"] = name
        for primitive in part["primitives"]:
            primitive["material"] = len(model["materials"])
        model["materials"].append(dict(name=name, pbrMetallicRoughness=dict(
            baseColorFactor=color, metallicFactor=0., roughnessFactor=.65)))
        model["meshes"].append(part)
    model["name"] = "Archive signal arm"
    model["nodes"] = [
        dict(name="mount", translation=ORIGIN, children=[1,2]),
        dict(name="base", translation=BASE, scale=(1.1,.18,.34), mesh=0),
        dict(name="hinge", translation=HINGE, rotation=quaternion(ANGLES[0]), children=[3,4]),
        dict(name="arm", translation=ARM, scale=(.78,.13,.18), mesh=1),
        dict(name="tip", translation=TIP, scale=(.20,.28,.22), mesh=2),
    ]
    model["scenes"] = [dict(nodes=[0])]
    model["animations"] = []
    for name, angles in (("folded", (ANGLES[0],)*len(KEYS)), ("signal-stroke", ANGLES)):
        time_input = accessor([(t,) for t in KEYS], "SCALAR")
        rotation = accessor([quaternion(a) for a in angles], "VEC4")
        model["animations"].append(dict(name=name,
            samplers=[dict(input=time_input,output=rotation,interpolation="LINEAR")],
            channels=[dict(sampler=0,target=dict(node=2,path="rotation"))]))
    model["buffers"].append(dict(byteLength=len(buffer),
        uri="data:application/octet-stream;base64,"+base64.b64encode(buffer).decode("ascii")))
    save(output, model)
