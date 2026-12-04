"""Compile source-room actor samples without changing their registered skin bindings."""

import struct

import numpy as np

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.skinned_mesh_export import add_accessor


OPACITY = "AZURE_node_opacity"


def read_actor_samples(path):
    def values(stream, layout):
        packet = struct.Struct(layout)
        return packet.unpack(stream.read(packet.size))

    result = {}
    with path.open("rb") as stream:
        magic, clips = values(stream, "<Ii")
        if magic != 0x41524333 or not 1 <= clips <= 29:
            raise ValueError("Invalid native window-actor sample header")
        for _ in range(clips):
            case, count, joints = values(stream, "<iii")
            if case in result or not 2 <= count <= 20000 or not 1 <= joints <= 256:
                raise ValueError("Invalid native window-actor sample dimensions")
            bindings = [values(stream, "<i?") for _ in range(joints)]
            if len({identity for identity, _ in bindings}) != joints:
                raise ValueError("Duplicate source window actor binding")
            poses = {identity: ([], [] if visibility else None) for identity, visibility in bindings}
            times = []
            for _ in range(count):
                time, = values(stream, "<f")
                times.append(time)
                for identity, visibility in bindings:
                    poses[identity][0].append(values(stream, "<10f"))
                    if visibility:
                        pose, = values(stream, "<f")
                        poses[identity][1].append(pose)
            result[case] = times, poses
        if stream.read(1):
            raise ValueError("Unexpected bytes after the window actor samples")
    return result


def continuous_quaternions(values):
    normalized = np.asarray(values, dtype="<f4").copy()
    length = np.linalg.norm(normalized, axis=1)
    if not np.isfinite(length).all() or np.min(length) <= 0:
        raise ValueError("Invalid sampled window actor rotation")
    normalized /= length[:, None]
    for index in range(1, len(normalized)):
        if np.dot(normalized[index - 1], normalized[index]) < 0:
            normalized[index] *= -1
    return normalized


def animate_actor(source, output, name, times, tracks, node_ids):
    document, payload = parse_glb(source)
    if document.get("animations"):
        raise ValueError("Expected an unanimated window actor mesh")
    if len(times) < 2 or times[0] != 0 or not all(0 <= a < b for a, b in zip(times, times[1:])):
        raise ValueError("Expected elapsed native window actor clock")
    if not tracks.keys() <= node_ids.keys() or not tracks:
        raise ValueError("A window actor sample lost its source binding")
    binary = bytearray(payload)
    key_times = add_accessor(document, binary, np.asarray(times, dtype="<f4").tobytes(), len(times), "SCALAR", 5126)
    document["accessors"][key_times].update(min=[0], max=[times[-1]])
    animation = {"name": name, "channels": [], "samplers": []}
    opacity = []
    for identity, (rows, visible) in tracks.items():
        local = np.asarray(rows, dtype="<f4")
        if local.shape != (len(times), 10) or not np.isfinite(local).all():
            raise ValueError("Malformed window actor transform samples")
        target = node_ids[identity]
        columns = (
            ("translation", "VEC3", local[:, :3] * np.array([1,1,-1], dtype="<f4")),
            ("rotation", "VEC4", continuous_quaternions(local[:, 3:7] * np.array([-1,-1,1,1], dtype="<f4"))),
            ("scale", "VEC3", local[:, 7:]),
        )
        for route, kind, data in columns:
            key = add_accessor(document, binary, data.tobytes(), len(times), kind, 5126)
            sampler = len(animation["samplers"])
            animation["samplers"].append({"input": key_times, "output": key, "interpolation": "LINEAR"})
            animation["channels"].append({"sampler": sampler, "target": {"node": target, "path": route}})
        if visible is not None:
            if len(visible) != len(times) or any(value not in (0, 1) for value in visible):
                raise ValueError("Invalid sampled window renderer visibility")
            key = add_accessor(document, binary, np.asarray(visible,dtype="<f4").tobytes(), len(times), "SCALAR", 5126)
            opacity.append({"node": target, "sampler": len(animation["samplers"])})
            animation["samplers"].append({"input": key_times, "output": key, "interpolation": "STEP"})
    if opacity:
        document.setdefault("extensionsUsed", []).append(OPACITY)
        animation["extensions"] = {OPACITY: {"schemaVersion": 1, "channels": opacity}}
    document["animations"] = [animation]
    document["buffers"][0]["byteLength"] = len(binary)
    write_glb(output, document, bytes(binary))
    return {"transformTracks": len(animation["channels"]), "visibilityTracks": len(opacity),
            "samples": len(times), "seconds": times[-1]}
