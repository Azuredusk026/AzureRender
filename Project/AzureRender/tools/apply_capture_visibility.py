"""Restore source hierarchy activation on selected imported renderers, including world-space batches."""
import argparse
from collections import Counter
import copy
import json
from pathlib import Path
from tempfile import TemporaryDirectory


def apply_capture(level, import_name, source_paths, frame):
    active = frame.get("activeObjects")
    renderers = frame.get("renderers")
    if (frame.get("metadataOnly") is not False or not isinstance(active, list) or not active
            or not all(isinstance(p, str) for p in active) or not isinstance(renderers, list)):
        raise ValueError("Expected a complete capture of active object paths and renderer states")
    if (not isinstance(source_paths, dict) or not source_paths
            or not all(isinstance(p, str) and p and all(p.split("/")) for p in source_paths.values())):
        raise ValueError("Expected a mapping of imported node keys to original object paths")
    counts = Counter(active)
    selected = set(source_paths.values())
    sources = {}
    for row in renderers:
        path = row["path"]
        if path in selected:
            if path in sources or type(row.get("enabled")) is not bool or counts[path] != 1:
                raise ValueError(f"Ambiguous renderer or inconsistent hierarchy: {path}")
            sources[path] = row["enabled"]
    result = copy.deepcopy(level)
    mapping = result.get("sceneImports", {}).get(import_name, {}).get("nodeMap", {})
    nodes = {node["id"]: node for node in result["nodes"]}
    if len(nodes) != len(result["nodes"]):
        raise ValueError("Duplicate scene node identifier")
    assigned = set()
    for key, path in source_paths.items():
        if counts[path.split("/", 1)[0]] != 1 or counts[path] > 1:
            raise ValueError(f"Unregistered or ambiguous source hierarchy: {path}")
        if counts[path] and path not in sources:
            raise ValueError(f"Active source object lacks its renderer state: {path}")
        node = nodes.get(mapping.get(key))
        if node is None or not node.get("resourceId"):
            raise ValueError(f"Imported renderer is missing: {key}")
        if node["id"] in assigned:
            raise ValueError(f"Multiple source assignments for scene node: {key}")
        assigned.add(node["id"])
        components = node.setdefault("components", {})
        component = components.setdefault("azure.renderable", {"type": "azure.renderable", "version": 1, "data": {}})
        if component.get("type") != "azure.renderable" or component.get("version") != 1 or not isinstance(component.get("data"), dict):
            raise ValueError(f"Unsupported renderable component: {key}")
        component["data"]["visible"] = sources.get(path, False)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("level", "paths", "capture", "destination"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--import-name", required=True)
    args = parser.parse_args()
    if args.destination.exists():
        parser.error("Choose a new output level path")
    source, paths, frame = (json.loads(path.read_bytes()) for path in (args.level, args.paths, args.capture))
    result = apply_capture(source, args.import_name, paths, frame)
    with TemporaryDirectory(dir=args.destination.parent) as directory:
        output = Path(directory) / "scene"
        output.write_text(json.dumps(result, indent=2), encoding="utf8")
        output.rename(args.destination)
