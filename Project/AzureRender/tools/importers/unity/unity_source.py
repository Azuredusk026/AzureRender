"""Identity, dependency tracking, and prefab expansion for Unity text serialization."""
from copy import deepcopy
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import re
import json

import yaml


HEADER = re.compile(r"^--- !u!(\d+) &(-?\d+)( stripped)?\s*$", re.MULTILINE)
GUID = re.compile(r"^guid:\s*([a-fA-F0-9]{32})\s*$", re.MULTILINE)
LOADER = getattr(yaml, "CBaseLoader", yaml.BaseLoader)
DEFAULT_ASSET_BYTES = 128 * 1024 * 1024


def local(reference):
    return str(reference.get("fileID", "0")) if reference else "0"


@dataclass
class Object:
    kind: str
    data: dict
    path: Path
    source_id: str
    stripped: bool = False


def project_root(path):
    root = Path(path).resolve()
    if (root / "Assets").is_dir():
        return root
    if root.is_dir():
        candidates = [child for child in root.iterdir() if child.is_dir() and (child / "Assets").is_dir()]
        if len(candidates) == 1:
            return candidates[0].resolve()
        if len(candidates) > 1:
            raise ValueError("Select one Unity project in this container")
    raise ValueError("Unity project requires Assets/")


class Project:
    def __init__(self, root, max_asset_bytes=DEFAULT_ASSET_BYTES):
        if max_asset_bytes < 1:
            raise ValueError("Asset byte limit must be positive")
        self.max_asset_bytes = max_asset_bytes
        self.root = project_root(root)
        self.assets = (self.root / "Assets").resolve()
        self.paths = {}
        self.dependencies = {}
        self.warnings = []
        self.cache = {}
        for meta in sorted(self.assets.rglob("*.meta")):
            self.relative(meta)
            with meta.open(encoding="utf-8-sig") as stream:
                guid = GUID.search(stream.read(768))
            path = meta.with_suffix("")
            if guid and path.is_file():
                key = guid[1].lower()
                if key in self.paths:
                    raise ValueError(f"Duplicate GUID {key}")
                self.relative(path)
                self.paths[key] = path

    def relative(self, path):
        resolved = path.resolve()
        if not resolved.is_relative_to(self.assets):
            raise ValueError("Input escapes Unity Assets/")
        return resolved.relative_to(self.root).as_posix()

    def read(self, path):
        name = self.relative(path)
        expected = path.stat().st_size
        if expected > self.max_asset_bytes:
            raise ValueError("Source asset exceeds byte limit: " + name)
        with path.open("rb") as stream:
            data = stream.read(expected + 1)
        if len(data) != expected:
            raise ValueError("Source changed while importing: " + name)
        digest = sha256(data).hexdigest()
        if self.dependencies.setdefault(name, digest) != digest:
            raise ValueError(f"Source changed while importing: {name}")
        return data

    def resolve(self, ref):
        guid = ref.get("guid", "").lower()
        if guid not in self.paths:
            raise ValueError(f"Unresolved Unity GUID {guid}, fileID {local(ref)}")
        path = self.paths[guid]
        meta = self.read(path.with_suffix(path.suffix + ".meta"))
        verified = GUID.search(meta.decode("utf-8-sig"))
        if not verified or verified[1].lower() != guid:
            raise ValueError(f"Source GUID changed while importing: {self.relative(path)}")
        return path

    def reference(self, obj):
        metadata = obj.path.with_suffix(obj.path.suffix + ".meta")
        match = GUID.search(self.read(metadata).decode("utf-8-sig"))
        if not match:
            raise ValueError("Embedded asset requires valid source metadata")
        return {"guid": match[1].lower(), "fileID": obj.source_id, "type": "2"}

    def objects(self, path):
        if path not in self.cache:
            source = self.read(path).decode("utf-8-sig")
            marks = list(HEADER.finditer(source))
            if not marks:
                raise ValueError(f"{self.relative(path)} requires Unity text serialization")
            result = {}
            for i, mark in enumerate(marks):
                end = marks[i + 1].start() if i + 1 < len(marks) else len(source)
                row = yaml.load(source[mark.end():end], Loader=LOADER)
                if not isinstance(row, dict) or len(row) != 1 or mark[2] in result:
                    raise ValueError(f"Invalid document in {self.relative(path)} at {mark[2]}")
                kind, data = next(iter(row.items()))
                result[mark[2]] = Object(kind, data or {}, path, mark[2], bool(mark[3]))
            self.cache[path] = result
        return self.cache[path]

    def warning(self, obj, field, reason):
        self.warnings.append({"source": self.relative(obj.path), "fileID": obj.source_id,
                              "field": field, "reason": reason})


def apply_override(obj, edit):
    path = edit["propertyPath"].replace(".Array.data[", "[").replace("]", "")
    keys = re.split(r"[.\[]", path)
    parent = obj.data
    for key in keys[:-1]:
        parent = parent[int(key)] if isinstance(parent, list) else parent[key]
    key = int(keys[-1]) if isinstance(parent, list) else keys[-1]
    old = parent[key]
    parent[key] = edit["objectReference"] if isinstance(old, dict) and "fileID" in old else edit["value"]


def scope_refs(value, identities):
    if isinstance(value, list):
        for el in value:
            scope_refs(el, identities)
    elif isinstance(value, dict):
        if "fileID" in value and "guid" not in value and local(value) in identities:
            value["fileID"] = identities[local(value)]
        else:
            for el in value.values():
                scope_refs(el, identities)


def expand(project, path, prefix="", stack=()):
    if path in stack:
        raise ValueError(f"Cyclic prefab dependency {project.relative(path)}")
    docs = deepcopy(project.objects(path))
    ids = {key: prefix + key for key in docs}
    # Resolve stripped aliases before resolving instance parents and override references.
    for key, obj in docs.items():
        if obj.stripped:
            instance = local(obj.data["m_PrefabInstance"])
            source = local(obj.data["m_CorrespondingSourceObject"])
            ids[key] = prefix + instance + "-" + source
    output = {}
    for key, obj in docs.items():
        if obj.kind != "PrefabInstance":
            continue
        ref = obj.data["m_SourcePrefab"]
        child_path = project.resolve(ref)
        scoped = prefix + key + "-"
        child = expand(project, child_path, scoped, (*stack, path))
        mod = obj.data.get("m_Modification", {})
        for edit in mod.get("m_Modifications", []):
            target = scoped + local(edit["target"])
            if edit["target"].get("guid") != ref.get("guid") or target not in child:
                project.warning(obj, edit["propertyPath"], "unresolved-prefab-target")
                continue
            try:
                edit = deepcopy(edit)
                if "objectReference" in edit:
                    scope_refs(edit["objectReference"], ids)
                apply_override(child[target], edit)
            except (KeyError, TypeError, ValueError, IndexError):
                project.warning(obj, edit["propertyPath"], "unsupported-prefab-override")
        removed = set()
        for target in mod.get("m_RemovedComponents", []):
            child_id = scoped + local(target)
            if child_id not in child:
                project.warning(obj, "m_RemovedComponents", "unresolved-removed-component")
            removed.add(child_id)
        removed_owners = {scoped + local(target) for target in mod.get("m_RemovedGameObjects", [])}
        descendants = {}
        owners = {}
        for child_id, part in child.items():
            owner = local(part.data.get("m_GameObject"))
            if part.kind in ("Transform", "RectTransform"):
                descendants.setdefault(local(part.data.get("m_Father")), []).append(child_id)
                owners[child_id] = owner
        stack_ids = [child_id for child_id, owner in owners.items() if owner in removed_owners]
        removed_transforms = set()
        while stack_ids:
            child_id = stack_ids.pop()
            if child_id in removed_transforms:
                continue
            removed_transforms.add(child_id)
            removed_owners.add(owners[child_id])
            stack_ids.extend(descendants.get(child_id, []))
        removed.update(removed_owners)
        for child_id, part in child.items():
            if local(part.data.get("m_GameObject")) in removed_owners:
                removed.add(child_id)
        for child_id in removed:
            child.pop(child_id, None)
        # Added objects and components are local documents; their stripped owner references
        # are resolved with the scene aliases below. The compiled tree uses m_Father.
        parent = local(mod.get("m_TransformParent"))
        for item in child.values():
            if item.kind in ("Transform", "RectTransform") and local(item.data.get("m_Father")) == "0":
                item.data["m_Father"] = {"fileID": ids.get(parent, parent)}
        if output.keys() & child.keys():
            raise ValueError("Colliding expanded prefab identities")
        output.update(child)
    for key, obj in docs.items():
        if not obj.stripped and obj.kind != "PrefabInstance":
            scope_refs(obj.data, ids)
            output[ids[key]] = obj
    return output


def write_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def component(kind, data, version=1):
    return {"type": kind, "version": version, "data": data}


def external(project, ref, expected):
    path = project.resolve(ref)
    obj = project.objects(path).get(local(ref))
    if obj is None or obj.kind != expected:
        raise ValueError(f"Expected {expected} at {project.relative(path)}#{local(ref)}")
    return obj
