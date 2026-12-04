"""Import registered native material assets into an isolated Room project."""

import json
from pathlib import Path
import re
import shutil
import subprocess

from tools.npr_room.reference_inventory import digest


DEFAULT_VALIDATOR = Path(__file__).resolve().parents[2] / "build/ninja-msvc-release/AzureMaterialValidator.exe"
UUID = re.compile(r"[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}")
BUNDLE = "story-window-materials"
IMAGE_EXTENSIONS = {".png", ".jpg", ".jpeg", ".webp"}


def validator_json(executable, *arguments):
    result = subprocess.run([executable, *arguments], capture_output=True, encoding="utf-8", timeout=30)
    if result.returncode:
        raise ValueError(result.stderr.strip() or "Native material validation failed")
    return json.loads(result.stdout)


def checked_source(root, path, sha256):
    if not path.is_file() or not path.resolve().is_relative_to(root):
        raise ValueError(f"Material asset is missing or outside the manifest: {path.name}")
    if not isinstance(sha256, str) or digest(path) != sha256:
        raise ValueError(f"Material asset digest does not match: {path.name}")


def stage_materials(assets, root, entries, validator, scratch, *, bundle=BUNDLE):
    if not re.fullmatch(r"[a-z0-9]+(?:-[a-z0-9]+)*", bundle):
        raise ValueError("Expected a portable material bundle name")
    if not isinstance(entries, list) or not entries:
        raise ValueError("Expected an array of registered material assets")
    ids = {json.loads(path.read_bytes())["id"] for path in assets.rglob("*.azmeta")}
    references = set()
    directory = assets / bundle
    directory.mkdir()
    documents, paths, receipt = {}, {}, []
    for entry in entries:
        if not isinstance(entry, dict) or set(entry) != {"path", "sha256", "metadataSHA256"}:
            raise ValueError("Expected path and both digests for each registered material asset")
        name = entry["path"]
        if (not isinstance(name, str) or ":" in name or "\\" in name
                or any(part in {"", ".", ".."} for part in name.split("/"))):
            raise ValueError(f"Expected a portable relative material asset path: {name}")
        source, target = root / name, directory / name
        metadata = source.with_name(source.name + ".azmeta")
        checked_source(root, source, entry["sha256"])
        checked_source(root, metadata, entry["metadataSHA256"])
        sidecar = json.loads(metadata.read_bytes())
        asset_id = sidecar.get("id")
        if (type(sidecar.get("schemaVersion")) is not int or sidecar["schemaVersion"] != 1
                or not isinstance(asset_id, str) or not UUID.fullmatch(asset_id)):
            raise ValueError(f"Invalid material asset metadata: {name}")
        is_material = target.suffix.lower() == ".azurematerial"
        if not is_material and target.suffix.lower() not in IMAGE_EXTENSIONS:
            raise ValueError(f"Unsupported Room material asset type: {name}")
        if asset_id in ids or target.exists():
            raise ValueError(f"Duplicate material asset UUID or path: {name}")
        dependencies = sidecar.get("dependencies", [])
        if not isinstance(dependencies, list) or any(not isinstance(ref, str) for ref in dependencies):
            raise ValueError(f"Invalid material asset dependencies: {name}")
        references.update(dependencies)
        ids.add(asset_id)
        target.parent.mkdir(parents=True, exist_ok=True)
        for path, destination, sha256 in (
            (source, target, entry["sha256"]),
            (metadata, target.with_name(target.name + ".azmeta"), entry["metadataSHA256"]),
        ):
            shutil.copyfile(path, destination)
            checked_source(directory, destination, sha256)
        if is_material:
            documents[asset_id] = target
        else:
            paths[asset_id] = str(target)
        receipt.append({**entry, "id": asset_id, "asset": f"assets:/{bundle}/{name}"})

    virtual_paths = {f"assets:/{path.relative_to(assets).as_posix()}"
                     for path in assets.rglob("*") if path.is_file() and path.suffix != ".azmeta"}
    for ref in sorted(references):
        if ref and not ref.startswith("engine:/") and ref not in ids and ref not in virtual_paths:
            raise ValueError(f"Unknown material asset dependency: {ref}")
    if not documents:
        raise ValueError("Expected a native material document")
    texture_paths = scratch / "material-textures.json"
    texture_paths.write_text(json.dumps(paths), encoding="utf-8")
    for document in documents.values():
        normalized = validator_json(validator, document)
        for value in normalized.get("textures", {}).values():
            if value["asset"] not in paths:
                raise ValueError(f"Unregistered material texture UUID: {value['asset']}")
        validator_json(validator, document, texture_paths)
    return documents, receipt


def bind_material_slots(row, validator, source, known_materials, known_slots):
    slots = row["materialSlots"]
    if not isinstance(slots, dict) or not slots:
        raise ValueError("Expected a nonempty material slot map")
    if known_slots is None:
        known_slots = set(validator_json(validator, "--slots", source)["slots"])
    for slot, asset_id in slots.items():
        if slot not in known_slots:
            raise ValueError(f"Unknown source material slot: {slot}")
        if not isinstance(asset_id, str) or asset_id not in known_materials:
            raise ValueError(f"Unregistered material UUID: {asset_id}")
    return known_slots, slots
