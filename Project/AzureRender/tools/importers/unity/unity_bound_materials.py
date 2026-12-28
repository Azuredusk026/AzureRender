"""Refresh native material profiles when a package retains its texture and UV layout."""
from __future__ import annotations

import base64
from hashlib import sha256
import json
import uuid

from unity_material import compile_material
from unity_material_profiles import match_profile
from unity_mesh import Model
from unity_source import external, write_json


def _identity(kind, value):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:" + kind + ":" + value))


def _document(assets, row, guid):
    identity = _identity("material", guid + ":" + str(row["fileID"]))
    name = "material-" + identity + ".azurematerial"
    target = assets / name
    info = assets / (name + ".azmeta")
    if (row.get("asset") != "assets:/" + name or target.resolve().parent != assets.resolve()
            or info.resolve().parent != assets.resolve() or json.loads(info.read_bytes())["id"] != identity):
        raise ValueError("Material identity mismatch")
    doc = json.loads(target.read_bytes())
    if doc["typeId"] != "azure.profile" or len(doc["surface"]["materials"]) != 1:
        raise ValueError("Expected one native surface per imported material")
    return target, doc


def _update_surface(doc, model):
    # The package may force an environment shell to render from both sides.
    original = doc["surface"]["materials"][0]
    material = model.data["materials"][0]
    material["doubleSided"] = original["doubleSided"]
    material["extras"].pop("unityUVBake", None)
    images = {}
    for index, image in enumerate(model.data.get("images", [])):
        raw = base64.b64decode(image["uri"].split(",", 1)[1], validate=True)
        images[str(index)] = _identity("image", sha256(raw).hexdigest())
    if (images != {k: v["asset"] for k, v in doc["textures"].items()}
            or model.data.get("textures", []) != doc["surface"].get("textures", [])):
        raise ValueError("Changed material texture bindings require a full export")
    if (original.get("alphaMode") != material.get("alphaMode")
            or original["pbrMetallicRoughness"]["baseColorFactor"][3] !=
            material["pbrMetallicRoughness"]["baseColorFactor"][3]):
        raise ValueError("Changed material transparency requires a full export")
    doc["surface"]["materials"][0] = material
    return original != material


def refresh_materials(project, assets, rows, profiles):
    """Recompile changed rules against their original assets before publishing any of them."""
    indexed = {path: guid for guid, path in project.paths.items()}
    shaders = any(kind == "shader" for kind, _, _ in profiles)
    existing = set()
    project.material_profiles = profiles
    project.preserve_unity_properties = any(
        r.get("preservedCount") or r.get("profile", {}).get("matchedBy") == "fallback" for r in rows)
    updates = []
    for row in rows:
        source = project.root / row["source"]
        guid = indexed.get(source)
        if not guid:
            raise ValueError("Missing original material identity")
        file_id = str(row["fileID"])
        previous = row.get("profile", {}).get("matchedBy") in ("material", "shader")
        if not (previous or shaders or ("material", guid, file_id) in profiles):
            continue
        ref = {"guid": guid, "fileID": file_id}
        obj = external(project, ref, "Material")
        if not previous and not match_profile(profiles, ref, obj.data.get("m_Shader"))[1]:
            continue
        target, doc = _document(assets, row, guid)
        if target in existing:
            raise ValueError("Repeated material identity")
        existing.add(target)
        model, audit = Model(), []
        compile_material(project, model, obj, audit, ref)
        record, = audit
        if row.get("scaleOffset") != record["scaleOffset"]:
            raise ValueError("Changed UV transforms require a full export")
        if set(record.get("unsupported", {})) - set(row.get("unsupported", {})):
            raise ValueError("New unsupported properties require a full export")
        dirty = _update_surface(doc, model)
        updates.append((target, doc, dirty, row, record))
    for target, doc, dirty, row, record in updates:
        if dirty:
            write_json(target, doc)
        ref = row["asset"]
        row.clear()
        row.update(record, asset=ref)
    return len(updates)
