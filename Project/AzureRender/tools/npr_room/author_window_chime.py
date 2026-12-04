"""Author a distinct three-tube wind chime for the story-window import replay."""

import argparse
import base64
from copy import deepcopy
import json
import math
from pathlib import Path
from struct import pack

from tools.build_face_sdf import write_glb
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.skinned_mesh_export import add_accessor
CUBE = Path(__file__).resolve().parents[2] / "assets_public/scene_inspector/assets/cube.gltf"


def turn(angle):
    return [0, 0, math.sin(angle / 2), math.cos(angle / 2)]


def author(model):
    doc = json.loads(CUBE.read_bytes())
    binary, offsets = bytearray(), []
    for buffer in doc["buffers"]:
        binary.extend(b"\x00" * (-len(binary) % 4))
        offsets.append(len(binary))
        binary.extend(base64.b64decode(buffer["uri"].split(",", 1)[1]))
    for view in doc["bufferViews"]:
        view["byteOffset"] = view.get("byteOffset", 0) + offsets[view["buffer"]]
        view["buffer"] = 0
    for key in ("images", "samplers", "textures"):
        doc.pop(key, None)
    doc["asset"]["generator"] = "AzureRender original window wind chime"
    doc["materials"] = []
    for name, color in (("Oxidized teal", [.025, .72, .82]), ("Copper", [.82, .24, .035])):
        doc["materials"].append({"name": name, "emissiveFactor": color,
                                "pbrMetallicRoughness": {"baseColorFactor": [*color, 1], "roughnessFactor": .7,
                                                         "metallicFactor": 0}})
    beam, tube = (deepcopy(doc["meshes"][0]) for _ in range(2))
    beam["primitives"][0]["material"], tube["primitives"][0]["material"] = 0, 1
    doc["meshes"] = [beam, tube]
    nodes = [
        {"name": "Header", "mesh": 0, "translation": [0, .10, 0], "scale": [.108, .015, .023]},
        {"name": "Left hanger", "mesh": 0, "translation": [-.037, .14, 0],
         "scale": [.007, .062, .008], "rotation": turn(-.62)},
        {"name": "Right hanger", "mesh": 0, "translation": [.037, .14, 0],
         "scale": [.007, .062, .008], "rotation": turn(.62)},
    ]
    roots, samplers, channels = [0, 1, 2], [], []
    times = add_accessor(doc, binary, pack("<5f", 0, .4, .8, 1.2, 1.6), 5, "SCALAR", 5126)
    doc["accessors"][times].update(min=[0], max=[1.6])
    for index, (x, length, amplitude) in enumerate(((-.065, .12, .25), (0, .19, -.20), (.065, .149, .34))):
        pivot = len(nodes)
        roots.append(pivot)
        nodes.extend([
            {"name": f"Pivot {index + 1}", "translation": [x, .10, 0], "children": [pivot + 1]},
            {"name": f"Tube {index + 1}", "mesh": 1, "translation": [0, -.016 - length / 2, 0],
             "scale": [.013, length / 2, .013]},
        ])
        poses = [v for angle in (0, amplitude, 0, -amplitude, 0) for v in turn(angle)]
        output = add_accessor(doc, binary, pack("<20f", *poses), 5, "VEC4", 5126)
        channels.append({"sampler": index, "target": {"node": pivot, "path": "rotation"}})
        samplers.append({"input": times, "output": output, "interpolation": "LINEAR"})
    doc["scene"], doc["scenes"], doc["nodes"] = 0, [{"nodes": roots}], nodes
    doc["animations"] = [{"name": "Authored wind sway", "samplers": samplers, "channels": channels}]
    doc["buffers"] = [{"byteLength": len(binary)}]
    write_glb(model, doc, bytes(binary))


def create(output):
    output.mkdir()
    asset = output / "three-tube-chime.glb"
    author(asset)
    instances = [
        {"node": "authored-chime-left", "translation": [3.91, 1.64, -1.03],
         "rotation": [0, 90, 0], "scale": [1, 1, 1], "clip": 0},
        {"node": "authored-chime-right", "translation": [3.91, 1.53, .34],
         "rotation": [0, 78, 0], "scale": [.64, .64, .64], "clip": 0},
    ]
    write(output / "bindings.json", {"schemaVersion": 1, "models": [
        {"id": "three-tube-chime", "path": asset.name, "sha256": digest(asset), "instances": instances}],
        "windows": [{"case": 3, "id": "wind-bell", "nodes": [row["node"] for row in instances]}]})


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--output", type=Path, required=True)
    create(cli.parse_args().output)
