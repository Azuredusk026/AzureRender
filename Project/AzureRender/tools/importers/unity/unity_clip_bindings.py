"""Renderer ownership and glTF channel data for one expanded Animator subtree."""
from dataclasses import dataclass

import numpy as np

from unity_source import external, local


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
            self.times = [t / rate for t in self.times]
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
        weights = self.target == "weights"
        kind = "SCALAR" if weights else "VEC" + str(self.values.shape[1])
        values = self.values.ravel() if weights else self.values
        # Preserve accessor order for the existing linear Euler and spline exports.
        if self.interpolation == "LINEAR":
            times = model.accessor(self.times, "SCALAR")
            output = model.accessor(values, kind)
        else:
            output = model.accessor(values, kind)
            times = model.accessor(self.times, "SCALAR")
        index = len(animation["samplers"])
        animation["samplers"].append({"input": times, "output": output, "interpolation": self.interpolation})
        animation["channels"].append({"sampler": index, "target": {"node": self.node, "path": self.target}})


def idle_binding(model, mesh_node, clips):
    """A constant channel must not override motion authored on another layer."""
    if all(clip.transforms or mesh_node in clip.morphs for clip in clips):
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
