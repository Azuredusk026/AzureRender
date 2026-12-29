"""Resolve versioned humanoid semantics once, before sampling any clip."""
from dataclasses import dataclass
import math


SIDES = ("left", "right")
REQUIRED = {"hips", "spine", "head"} | {
    side + joint for side in SIDES
    for joint in ("UpperLeg", "LowerLeg", "Foot", "UpperArm", "LowerArm", "Hand")
}


def parents_from_children(nodes):
    parents = [-1] * len(nodes)
    for parent, node in enumerate(nodes):
        for child in node.get("children", []):
            if type(child) is not int or not 0 <= child < len(nodes) or parents[child] != -1:
                raise ValueError("Invalid or multiply parented skeleton node")
            parents[child] = parent
    return parents


def bind_humanoid(nodes, parents, contract):
    if contract.get("schemaVersion") != 1 or not isinstance(contract.get("bones"), dict):
        raise ValueError("Expected a version 1 humanoid bone map")
    bones = contract["bones"]
    if missing := REQUIRED.difference(bones):
        raise ValueError(f"Missing humanoid joints: {sorted(missing)}")
    if len(parents) != len(nodes):
        raise ValueError("Inconsistent skeleton size")
    paths = {}
    for index in range(len(nodes)):
        chain, seen = [], set()
        current = index
        while current != -1:
            if type(current) is not int or not 0 <= current < len(nodes) or current in seen:
                raise ValueError("Invalid skeleton parent or cycle")
            seen.add(current)
            name = nodes[current].get("name", "")
            if not name or "/" in name:
                break
            chain.append(name)
            current = parents[current]
        if current == -1:
            paths.setdefault("/".join(reversed(chain)), []).append(index)
    result = {}
    for semantic, path in bones.items():
        candidates = paths.get(path, []) if isinstance(path, str) else []
        if len(candidates) != 1:
            raise ValueError(f"Expected one complete path for {semantic}: {path}")
        result[semantic] = candidates[0]
    if len(set(result.values())) != len(result):
        raise ValueError("Humanoid joints must be distinct")

    def check_chain(*keys):
        selected = [key for key in keys if key in bones]
        for ancestor, child in zip(selected, selected[1:]):
            if not bones[child].startswith(bones[ancestor] + "/"):
                raise ValueError(f"{child} must descend from {ancestor}")

    check_chain("hips", "spine", "chest", "upperChest", "neck", "head")
    for side in SIDES:
        check_chain("hips", side+"UpperLeg", side+"LowerLeg", side+"Foot", side+"Toes")
        check_chain("spine", side+"Shoulder", side+"UpperArm", side+"LowerArm", side+"Hand")
    return result


@dataclass(frozen=True)
class HumanoidPair:
    source: dict
    target: dict

    @property
    def indices(self):
        return {index: self.source[key] for key, index in self.target.items() if key in self.source}

    def translation_scale(self, source_world, target_world):
        def length(joints, world):
            total = 0.
            for side in SIDES:
                leg = [world[joints[side+key]][:3, 3] for key in ("UpperLeg", "LowerLeg", "Foot")]
                for a, b in zip(leg, leg[1:]):
                    segment = math.dist(a, b)
                    if not math.isfinite(segment) or segment < 1.e-8:
                        raise ValueError("Degenerate humanoid leg segment")
                    total += segment
            return total
        return length(self.target, target_world) / length(self.source, source_world)
