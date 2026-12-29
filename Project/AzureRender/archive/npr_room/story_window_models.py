"""Stage immutable, self-contained GLB models and room instances from a local manifest."""

import math
from pathlib import Path
import re
import shutil

from tools.build_face_sdf import parse_glb
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_window_materials import bind_material_slots


def unique_id(value, used):
    if not isinstance(value, str) or not re.fullmatch(r"[a-z0-9]+(?:-[a-z0-9]+)*", value) or value in used:
        raise ValueError(f"Invalid or duplicate model instance identifier: {value}")
    used.add(value)
    return value


def source_glb(root, path, expected):
    if not isinstance(path, str) or not path or Path(path).anchor:
        raise ValueError("Expected a relative GLB source path")
    source = (root / path).resolve()
    if not source.is_relative_to(root) or source.suffix.lower() != ".glb" or not source.is_file():
        raise ValueError(f"Relative GLB source is missing or outside the manifest: {path}")
    if not isinstance(expected, str) or not re.fullmatch("[0-9a-f]{64}", expected) or digest(source) != expected:
        raise ValueError(f"GLB digest does not match the manifest: {path}")
    doc, _ = parse_glb(source)
    if (doc.get("asset", {}).get("version") != "2.0" or not doc.get("meshes")
            or any("uri" in buffer for buffer in doc.get("buffers", []))
            or any(not image.get("uri", "data:").startswith("data:") for image in doc.get("images", []))):
        raise ValueError(f"Expected a self-contained glTF 2.0 mesh: {path}")
    return source, len(doc.get("animations", []))


def transform(row):
    data = {key: row[key] for key in ("translation", "rotation", "scale")}
    for key, values in data.items():
        if (not isinstance(values, list) or len(values) != 3
                or any(type(value) not in (int, float) or not math.isfinite(value) for value in values)):
            raise ValueError(f"Expected three finite values for {key}")
    if any(value <= 0 for value in data["scale"]):
        raise ValueError("Model instance scale must be positive")
    return data


def stage_models(assets, level, root, models, materials=None, validator=None):
    if not isinstance(models, list):
        raise ValueError("Expected an array of window models")
    used_assets, used_nodes = {item["id"] for item in level["resources"]}, {item["id"] for item in level["nodes"]}
    refs, used_models = [], set()
    for model in models:
        if not isinstance(model, dict) or set(model) != {"id", "path", "sha256", "instances"}:
            raise ValueError("Expected id, path, sha256 and instances in each window model")
        name = unique_id(model["id"], used_models)
        resource = unique_id("story-window-model-" + name, used_assets)
        source, clips = source_glb(root.resolve(), model["path"], model["sha256"])
        instances = model["instances"]
        if not isinstance(instances, list) or not instances:
            raise ValueError(f"Model requires an instance: {name}")

        staged_names, graphs, nodes = [], {}, []
        known_slots = None
        supported = {"node", "translation", "rotation", "scale", "clip"}
        if materials is not None:
            supported.add("materialSlots")
        for row in instances:
            fields = {"node", "translation", "rotation", "scale"}
            if not isinstance(row, dict) or not fields <= row.keys() <= supported:
                raise ValueError("Invalid fields on window model instance")
            node = unique_id(row["node"], used_nodes)
            components = {
                "azure.transform": {"type": "azure.transform", "version": 1, "data": transform(row)},
                "azure.renderable": {"type": "azure.renderable", "version": 1, "data": {"visible": False}},
            }
            if "clip" in row:
                clip = row["clip"]
                if type(clip) is not int or not 0 <= clip < clips:
                    raise ValueError(f"Animation clip is out of range for {node}")
                graph = f"{resource}-clip-{clip}.json"
                graphs[clip] = graph
                components["azure.animator"] = {"type": "azure.animator", "version": 1,
                                                "data": {"asset": "assets:/" + graph, "state": "play"}}
            entry = {"id": node, "name": node, "resourceId": resource, "components": components}
            if "materialSlots" in row:
                known_slots, entry["materialSlots"] = bind_material_slots(
                    row, validator, source, materials, known_slots)
            nodes.append(entry)
            staged_names.append(node)

        asset = resource + ".glb"
        if (assets / asset).exists() or any((assets / graph).exists() for graph in graphs.values()):
            raise ValueError(f"Window model would replace an existing asset: {resource}")
        shutil.copyfile(source, assets / asset)
        if digest(assets / asset) != model["sha256"]:
            raise ValueError(f"GLB changed while staging: {source.name}")
        for clip, graph in graphs.items():
            write(assets / graph, {"schemaVersion": 1, "initial": "play",
                                  "states": [{"name": "play", "clip": clip, "loop": True}], "transitions": []})
        level["resources"].append({"id": resource, "asset": "assets:/" + asset})
        level["nodes"].extend(nodes)
        refs.append({"id": name, "asset": asset, "sha256": model["sha256"], "instances": staged_names})
    return refs
