"""Bake bounded native particle poses from sampled Unity particle systems."""

from collections import defaultdict
from math import atan2, cos, hypot, isfinite, sin, sqrt
import struct

import numpy as np

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.skinned_mesh_export import add_accessor


RECORD = struct.Struct("<Ii13f4B")


def read_samples(path, *, max_retained=128):
    """Read source particle frames with an explicit per-renderer sample bound."""
    if type(max_retained) is not int or not 1 <= max_retained <= 4096:
        raise ValueError("Room particle sample retention must be between 1 and 4096")
    with path.open("rb") as stream:
        def read(fmt):
            size = struct.calcsize(fmt)
            return struct.unpack(fmt, stream.read(size))

        magic, steps, interval, count = read("<IIfI")
        if magic != 0x32525041 or not 1 <= steps <= 1024 or not 0 < interval <= 1 or not 1 <= count <= 128:
            raise ValueError("Invalid Room particle sample header")
        renderers = {}
        for _ in range(count):
            key, meshes = read("<ii")
            if key in renderers or not 0 <= meshes <= 4:
                raise ValueError("Invalid Room particle renderer directory")
            renderers[key] = {"meshCount": meshes, "frames": [], "sourceCounts": []}
        for _ in range(steps):
            for renderer in renderers.values():
                source, kept = read("<ii")
                if not 0 <= kept <= min(source, max_retained):
                    raise ValueError("Invalid Room particle frame size")
                items = [RECORD.unpack(stream.read(RECORD.size)) for _ in range(kept)]
                renderer["sourceCounts"].append(source)
                renderer["frames"].append(items)
        if stream.read(1):
            raise ValueError("Unexpected bytes at the end of the Room particle sample")
    return interval, renderers


def pose_slots(frames):
    """Keep a slot assigned while an individual source particle stays visible."""
    slots, assigned = [], {}
    for index, frame in enumerate(frames):
        assigned = {seed: slot for seed, slot in assigned.items() if seed in frame}
        vacancy = [slot for slot in range(len(slots)) if slot not in assigned.values()]
        for seed, sample in frame.items():
            if seed not in assigned:
                if vacancy:
                    assigned[seed] = vacancy.pop()
                else:
                    assigned[seed] = len(slots)
                    slots.append([None] * len(frames))
            slots[assigned[seed]][index] = sample
    return slots


def product(a, b):
    x, y, z, w = a
    i, j, k, l = b
    return (w*i+x*l+y*k-z*j, w*j-x*k+y*l+z*i, w*k+x*j-y*i+z*l, w*l-x*i-y*j-z*k)


def particle_pose(sample, camera, billboard):
    if not all(map(isfinite, sample[2:12])):
        raise ValueError("Expected finite sampled Room particle transforms")
    x, y, z = sample[2:5]
    position = x, y, -z
    scale = tuple(max(abs(value), 1e-6) for value in sample[5:8])
    rx, ry, rz, rw = sample[8:12]
    rotation = -rx, -ry, rz, rw
    if billboard:
        dx, dy, dz = (a - b for a, b in zip(camera, position, strict=True))
        yaw = atan2(dx, dz) / 2
        pitch = -atan2(dy, hypot(dx, dz)) / 2
        roll = atan2(rz, rw)
        rotation = product(product((0, sin(yaw), 0, cos(yaw)), (sin(pitch), 0, 0, cos(pitch))),
                           (0,0,sin(roll),cos(roll)))
    norm = sqrt(sum(component * component for component in rotation))
    if not norm:
        raise ValueError("A Room particle has no rotation")
    opacity = sample[-1] / 255
    return position, tuple(component / norm for component in rotation), scale, opacity


def bake_variant(mesh, output, frames, interval, variant, camera, billboard):
    rows = [{sample[0]: particle_pose(sample, camera, billboard) for sample in frame if sample[1] == variant}
            for frame in frames]
    slots = pose_slots(rows)
    if not slots:
        return 0
    document, payload = parse_glb(mesh)
    node, = document["nodes"]
    scene = document["scenes"][document.get("scene", 0)]
    if scene["nodes"] != [0] or document.get("animations") or set(node) - {"name", "mesh"}:
        raise ValueError("Expected a single untransformed source particle mesh")
    extension = "AZURE_node_opacity"
    document.setdefault("extensionsUsed", []).append(extension)
    nodes = document["nodes"] = []
    scene["nodes"] = list(range(len(slots)))
    animation = {"name": "source-particle-motion", "channels": [], "samplers": [],
                 "extensions": {extension: {"schemaVersion": 1, "channels": []}}}
    binary = bytearray(payload)
    clock = np.arange(len(frames), dtype="<f4") * interval
    times = add_accessor(document, binary, clock.astype("<f4").tobytes(), len(clock), "SCALAR", 5126)
    document["accessors"][times].update(min=[0], max=[float(clock[-1])])
    for index, track in enumerate(slots):
        next_pose = next(entry for entry in track if entry is not None)
        columns = defaultdict(list)
        for pose in track:
            if pose is not None:
                next_pose = pose
            position, rotation, scale, opacity = next_pose
            columns["translation"].append(position)
            columns["rotation"].append(rotation)
            columns["scale"].append(scale)
            columns["opacity"].append(opacity if pose is not None else 0.0)
        nodes.append({"name": f"source-particle-{index}", "mesh": node["mesh"],
                      "extensions": {extension: {"schemaVersion": 1, "opacity": columns["opacity"][0]}}})
        for path, kind in (("translation", "VEC3"), ("rotation", "VEC4"), ("scale", "VEC3"), ("opacity", "SCALAR")):
            data = np.asarray(columns[path], dtype="<f4")
            key = add_accessor(document, binary, data.tobytes(), len(track), kind, 5126)
            sampler = len(animation["samplers"])
            animation["samplers"].append({"input": times, "output": key, "interpolation": "LINEAR"})
            if path == "opacity":
                animation["extensions"][extension]["channels"].append({"node": index, "sampler": sampler})
            else:
                animation["channels"].append({"sampler": sampler, "target": {"node": index, "path": path}})
    document["animations"] = [animation]
    document["buffers"][0]["byteLength"] = len(binary)
    write_glb(output, document, bytes(binary))
    return len(slots)
