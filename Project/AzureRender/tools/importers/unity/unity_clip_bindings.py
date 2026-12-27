"""Renderer ownership and glTF channel data for one expanded Animator subtree."""
from dataclasses import dataclass
import re
import zlib

import numpy as np

from unity_source import external, local


class AnimationPaths(dict):
    """Resolve an exported Unity path identifier only when one transform owns its CRC."""
    def __init__(self, entries):
        super().__init__((name, i) for name, i in entries.items() if i is not None)
        self.identifiers = {}
        self.mesh_nodes = {}
        for name, index in entries.items():
            code = zlib.crc32(name.encode())
            self.identifiers[code] = name if index is not None and code not in self.identifiers else None

    def resolve(self, path):
        if path in self:
            return path
        match = re.fullmatch(r"path_0x([0-9a-fA-F]{8})(?:_\w+)?", path)
        if match:
            return self.identifiers.get(int(match[1], 16)) or path
        return path


def renderer_bindings(compiler, root, indices, current, current_names):
    """Resolve morph names against their own mesh, stopping at nested Animators."""
    bindings = {}
    pending = [root]
    while pending:
        key = pending.pop()
        owner = local(compiler.transforms[key].data["m_GameObject"])
        parts = compiler.components[owner]
        if key != root and parts.get("Animator"):
            continue
        pending.extend(compiler.children[key])
        sources = list(parts.get("SkinnedMeshRenderer", []))
        if parts.get("MeshRenderer") and parts.get("MeshFilter"):
            sources.append(parts["MeshFilter"][0])
        sources = [obj for obj in sources if local(obj.data.get("m_Mesh")) != "0"]
        if not sources:
            continue
        if len(sources) > 1:
            raise ValueError("Ambiguous animation renderer on transform " + key)
        source = sources[0]
        if source.kind == "MeshFilter":
            bindings[indices[key]] = {}
            continue
        if key == current:
            names = current_names
        else:
            ref = compiler.resource_ref(source.data["m_Mesh"])
            mesh = external(compiler.project, ref, "Mesh")
            names = [row["name"] for row in mesh.data.get("m_Shapes", {}).get("channels", [])]
        slots = {}
        for slot, name in enumerate(names):
            slots[name] = slot if name not in slots else None
        bindings[indices[key]] = slots
    return bindings


@dataclass
class Channel:
    """A packed sampler, independent of each glTF model's accessor indices."""
    node: int
    target: str
    times: list[float]
    values: np.ndarray
    interpolation: str

    def retime(self, rate):
        if rate != 1:
            # The union of independently authored components can collide again
            # after speed conversion. Keep the whole last key, including slopes.
            times = np.asarray(self.times, dtype=np.float64) / rate
            native = times.astype("<f4")
            if not np.isfinite(native).all() or np.any(native < 0) or np.any(np.diff(native) < 0):
                raise ValueError("Invalid animation time after speed conversion")
            keep = np.r_[native[1:] != native[:-1], True]
            if not keep.all():
                stride = 3 if self.interpolation == "CUBICSPLINE" else 1
                rows = self.values.reshape(len(native), stride, -1)
                self.values = rows[keep].reshape(-1, rows.shape[-1])
            self.times = native[keep].tolist()
            if self.interpolation == "CUBICSPLINE":
                # Hermite slopes are derivatives with respect to the new seconds.
                self.values[0::3] *= rate
                self.values[2::3] *= rate
        return self

    def cover_clock(self, duration, *, include_start=True):
        # Extend only a missing boundary. The interior tangents remain authored.
        before = include_start and np.float32(self.times[0]) > 0
        after = np.float32(duration) > np.float32(self.times[-1])
        if not before and not after:
            return
        cubic = self.interpolation == "CUBICSPLINE"
        rows = self.values.reshape(len(self.times), 3 if cubic else 1, -1)
        extended = np.pad(rows, ((int(before), int(after)), (0, 0), (0, 0)), mode="edge")
        if before:
            self.times.insert(0, 0.)
            if cubic:
                extended[0, (0, 2)] = extended[1, 0] = 0
        if after:
            self.times.append(duration)
            if cubic:
                extended[-1, (0, 2)] = extended[-2, 2] = 0
        self.values = extended.reshape(-1, rows.shape[-1])

    def write(self, model, animation):
        weights = self.target in ("weights", "opacity")
        kind = "SCALAR" if weights else "VEC" + str(self.values.shape[1])
        values = self.values.ravel() if weights else self.values
        def time_accessor():
            # A sampled rig shares its clock across all joints. The key includes
            # every bit of the post-retiming float32 input.
            times = np.asarray(self.times, dtype="<f4")
            if not hasattr(model, "animation_times"):
                model.animation_times = {}
            key = times.tobytes()
            if key not in model.animation_times:
                model.animation_times[key] = model.accessor(times, "SCALAR")
            return model.animation_times[key]

        # Preserve accessor order for the existing linear Euler and spline exports.
        if self.interpolation == "LINEAR":
            times = time_accessor()
            output = model.accessor(values, kind)
        else:
            output = model.accessor(values, kind)
            times = time_accessor()
        index = len(animation["samplers"])
        animation["samplers"].append({"input": times, "output": output, "interpolation": self.interpolation})
        if self.target == "opacity":
            if "AZURE_node_opacity" not in model.data.setdefault("extensionsUsed", []):
                model.data["extensionsUsed"].append("AZURE_node_opacity")
            extension = animation.setdefault("extensions", {}).setdefault(
                "AZURE_node_opacity", {"schemaVersion": 1, "channels": []})
            extension["channels"].append({"node": self.node, "sampler": index})
        else:
            animation["channels"].append({"sampler": index, "target": {"node": self.node, "path": self.target}})


def idle_binding(model, mesh_node, clips):
    """A constant channel must not override motion authored on another layer."""
    if all(any(t.target != "opacity" for t in clip.transforms) or mesh_node in clip.morphs for clip in clips):
        return None
    used = {(track.node, track.target) for clip in clips for track in clip.transforms}
    nodes = model.data["nodes"]
    for node in (mesh_node, 0):
        for target, default in (("translation", [0., 0., 0.]), ("scale", [1., 1., 1.]),
                                ("rotation", [0., 0., 0., 1.])):
            if (node, target) not in used:
                return node, target, nodes[node].get(target, default)
    # A fully animated mesh and root need one inert leaf, shared by all idle clips.
    children = nodes[mesh_node].setdefault("children", [])
    names = {nodes[i]["name"] for i in children}
    name = "AnimationClock"
    while name in names:
        name += "_"
    children.append(len(nodes))
    nodes.append({"name": name})
    return len(nodes) - 1, "translation", [0., 0., 0.]
