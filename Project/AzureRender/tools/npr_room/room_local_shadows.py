"""Rebuild the local fill volume and finite-distance desk contact masks."""
import argparse
from io import BytesIO
import json
from pathlib import Path
import struct

import numpy as np
from PIL import Image

from tools.build_face_sdf import parse_glb
from tools.npr_room.receiver_contact import combine_coverage, visibility_mask
from tools.npr_room.room_night import digest
from tools.npr_room.room_relight import apply, encode
from tools.npr_room.room_seat_support import load_triangles
from tools.npr_room.room_shadow_receiver import _receiver


def world_transform(nodes, key):
    chain = []
    while key:
        if key in chain:
            raise ValueError("Cyclic receiver hierarchy")
        chain.append(key)
        key = nodes[key].get("parentId")
    result = np.eye(4)
    for name in reversed(chain):
        data = nodes[name]["components"].get("azure.transform", {}).get("data", {})
        angles = np.radians(data.get("rotation", [0]*3))*[-1, 1, -1]
        c, d, e = np.cos(angles)
        j, k, l = np.sin(angles)
        local = np.eye(4)
        local[:3, 3] = data.get("translation", [0]*3)
        local[:3, :3] = (np.array([[1, 0, 0], [0, c, -j], [0, j, c]])
                         @ np.array([[d, 0, k], [0, 1, 0], [-k, 0, d]])
                         @ np.array([[e, -l, 0], [l, e, 0], [0, 0, 1]])
                         @ np.diag(data.get("scale", [1]*3)))
        result = result @ local
    return result


def influence(origin, box):
    rows = []
    for normal, half, shift in zip(box["rows"], box["extent"], box["offset"], strict=True):
        if half <= 0 or len(normal) != 3:
            raise ValueError("Invalid light extents")
        translation = (shift-sum(a*b for a, b in zip(origin, normal, strict=True)))/half
        rows.append([v/half for v in normal]+[translation])
    if len(rows) != 3 or not np.isfinite(rows).all() or abs(np.linalg.det(np.array(rows)[:, :3])) < 1.e-10:
        raise ValueError("Singular light volume")
    return dict(enabled=True, falloffThreshold=0, worldToBox=rows)


def update_mask(path, geometry, projection, config):
    doc, data = parse_glb(path)
    image, = doc["images"]
    view = doc["bufferViews"][image["bufferView"]]
    offset = view["byteOffset"]
    if (image["mimeType"] != "image/png" or image["bufferView"] != len(doc["bufferViews"])-1
            or offset+view["byteLength"] > len(data) or offset+view["byteLength"]+3 < len(data)):
        raise ValueError("Expected a trailing PNG mask")
    layer = Image.open(BytesIO(data[offset:offset+view["byteLength"]]))
    if layer.mode != "RGBA" or layer.size != (1280, 896):
        raise ValueError("Unexpected receiver coverage format")
    blocked = visibility_mask(geometry, *projection, layer.size, reach=config["reach"], samples=config["samples"])
    layer.putalpha(Image.fromarray(combine_coverage(np.asarray(layer.getchannel("A")), blocked, config["strength"])))
    buf = BytesIO()
    layer.save(buf, format="PNG")
    view["byteLength"] = buf.tell()
    binary = data[:offset]+buf.getvalue()+bytes(-buf.tell() % 4)
    doc["buffers"][0]["byteLength"] = len(binary)
    text = encode(doc)
    text += b" "*(-len(text) % 4)
    header = struct.pack("<4s4I", b"glTF", 2, 28+len(text)+len(binary), len(text), 0x4e4f534a)
    return header+text+struct.pack("<II", len(binary), 0x004e4942)+binary


def plan(assets):
    root = assets.resolve(strict=True)
    cfg = json.loads(Path(__file__).with_name("local-shadows.json").read_bytes())
    if cfg["schemaVersion"] != 1:
        raise ValueError("Unsupported contact recipe")

    def file(name):
        p = root/name
        if not p.is_relative_to(root) or p.resolve(strict=True) != p:
            raise ValueError("Unrecognized receiver path")
        return p

    changes = {}
    path = file("room.azurelevel")
    raw = path.read_bytes()
    if digest(raw) not in cfg["level"].values():
        raise ValueError("Unrecognized lighting inputs")
    scene = json.loads(raw)
    nodes = {n["id"]: n for n in scene["nodes"]}
    light, = [light for light in scene["lights"] if light["id"] == cfg["bounce"]]
    anchor = nodes[light["nodeId"]]["components"]["azure.transform"]["data"]["translation"]
    light["shape"]["influenceBox"] = influence(anchor, cfg["box"])
    if digest(encode(scene)) != cfg["level"]["after"]:
        raise ValueError("Unexpected lighting output")
    if raw != encode(scene):
        changes[path] = raw, encode(scene)

    def mesh(name):
        source = cfg["meshes"][name]
        model = file(source["file"])
        if digest(model.read_bytes()) != source["sha256"]:
            raise ValueError("Changed caster: "+name)
        transform = world_transform(nodes, source["node"])
        return load_triangles(model) @ transform[:3, :3].T + transform[:3, 3]

    table = mesh(cfg["receiver"])
    height = table[:, :, 1].max()
    lamp = world_transform(nodes, cfg["lamp"])[:3, 3]
    _, _, lower, extent = _receiver(table, height, lamp)
    for name, entry in cfg["layers"].items():
        path = file(name)
        before = path.read_bytes()
        geometry = np.concatenate([mesh(caster) for caster in entry["casters"]])
        if digest(before) == entry["after"]:
            continue
        if digest(before) != entry["before"]:
            raise ValueError("Changed receiver: "+name)
        output = update_mask(path, geometry, (height, lower, extent), cfg)
        if digest(output) != entry["after"]:
            raise ValueError("Unexpected mask: "+name)
        changes[path] = before, output
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets)
    if args.apply:
        apply(changes)
    print([str(path) for path in changes])
