"""Apply a Unity clip's local position endpoint to an imported level (requires PyYAML)."""
import argparse
import copy
import json
import math
from pathlib import Path

import yaml


def unique(items, label):
    matches = list(items)
    if len(matches) != 1:
        raise ValueError(f"Expected one {label}, found {len(matches)}")
    return matches[0]


def read_pose(text, path, endpoint):
    # Asset text starts with Unity's tagged document directive. Read its plain mapping.
    lines = text.splitlines()
    start = unique((i for i, line in enumerate(lines) if line == "AnimationClip:"), "AnimationClip")
    clip = yaml.safe_load("\n".join(lines[start:]))["AnimationClip"]
    curve = unique((row for row in clip["m_PositionCurves"] if (row["path"] or "") == path),
                   f"local position curve for {path!r}")
    keys = curve["curve"]["m_Curve"]
    times = [float(key["time"]) for key in keys]
    if not times or not all(map(math.isfinite, times)) or any(a >= b for a, b in zip(times, times[1:])):
        raise ValueError("Expected finite position key times in ascending order")
    value = keys[{"first": 0, "last": -1}[endpoint]]["value"]
    x, y, z = (float(value[axis]) for axis in "xyz")
    if not all(map(math.isfinite, (x, y, z))):
        raise ValueError("Non-finite local translation")
    return [x, y, -z if z else 0.0]


def apply_pose(level, root_id, path, translation):
    result = copy.deepcopy(level)
    nodes = result["nodes"]
    node = unique((n for n in nodes if n["id"] == root_id), f"root {root_id!r}")
    for name in path.split("/") if path else ():
        node = unique((n for n in nodes if n.get("parentId") == node["id"] and n["name"] == name),
                      f"child {name!r} of {node['id']!r}")
    components = node.setdefault("components", {})
    transform = components.setdefault("azure.transform", {
        "type": "azure.transform", "version": 1,
        "data": {"rotation": [0, 0, 0], "scale": [1, 1, 1]}})
    transform["data"]["translation"] = translation
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", type=Path)
    parser.add_argument("clip", type=Path)
    parser.add_argument("output", type=Path, help="New level file")
    parser.add_argument("--root", required=True, help="Level node ID bearing the animator")
    parser.add_argument("--path", required=True, help="Clip binding relative to the animator, with / separators")
    parser.add_argument("--endpoint", choices=("first", "last"), required=True)
    args = parser.parse_args()
    translation = read_pose(args.clip.read_text(encoding="utf-8-sig"), args.path, args.endpoint)
    result = apply_pose(json.loads(args.level.read_bytes()), args.root, args.path, translation)
    data = json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
    with args.output.open("x", encoding="utf-8") as output:
        output.write(data)


if __name__ == "__main__":
    main()
