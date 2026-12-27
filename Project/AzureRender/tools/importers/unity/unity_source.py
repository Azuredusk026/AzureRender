"""Identity, dependency tracking, and prefab expansion for Unity text serialization."""
from copy import deepcopy
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import re
import json
import os
import stat

import yaml
from yaml.events import (DocumentEndEvent, DocumentStartEvent, MappingEndEvent, MappingStartEvent,
                         ScalarEvent, SequenceEndEvent, SequenceStartEvent, StreamEndEvent)


HEADER = re.compile(r"^--- !u!(\d+) &(-?\d+)( stripped)?\s*$", re.MULTILINE)
GUID = re.compile(r"^guid:\s*([a-fA-F0-9]{32})\s*$", re.MULTILINE)
LOADER = getattr(yaml, "CBaseLoader", yaml.BaseLoader)
DEFAULT_ASSET_BYTES = 128 * 1024 * 1024


def local(reference):
    return str(reference.get("fileID", "0")) if reference else "0"


def load_document(text):
    """Read the Unity YAML subset as strings, without a second tree of YAML Nodes."""
    if "&" in text and "*" in text:
        return yaml.load(text, Loader=LOADER)  # Preserve aliases with the existing string-only loader.
    loader = LOADER(text)
    get = loader.get_event

    def value(event, depth=0):
        if depth > 128:
            raise ValueError("Excessive Unity YAML nesting")
        if type(event) is ScalarEvent:
            return event.value
        if type(event) is MappingStartEvent:
            result = {}
            while type(key := get()) is not MappingEndEvent:
                if type(key) is not ScalarEvent:
                    raise ValueError("Expected a scalar Unity mapping key")
                result[key.value] = value(get(), depth+1)
            return result
        if type(event) is SequenceStartEvent:
            rows = []
            while type(child := get()) is not SequenceEndEvent:
                rows.append(value(child, depth+1))
            return rows
        raise ValueError("Unsupported Unity YAML reference or event")

    try:
        get()  # StreamStart
        if type(get()) is not DocumentStartEvent:
            raise ValueError("Missing Unity YAML body")
        row = value(get())
        if type(get()) is not DocumentEndEvent or type(get()) is not StreamEndEvent:
            raise ValueError("Unexpected document in Unity YAML body")
        return row
    finally:
        loader.dispose()


_SCALAR_FIELDS = ("serializedVersion", "time", "value", "inSlope", "outSlope", "tangentMode",
                  "weightedMode", "inWeight", "outWeight")
_SCALAR_ROW = re.compile("".join(("      - " if i == 0 else "        ") + field + r": ([-+.0-9eE]+|[-+]?Infinity)" + "\n"
                                 for i, field in enumerate(_SCALAR_FIELDS)))


def animation_document(text):
    """Fast path for Unity's repeated plain scalar rows. Other YAML goes to the normal reader."""
    start = text.find("\n  m_FloatCurves:\n")
    end = text.find("\n  m_PPtrCurves:", start)
    if start < 0 or end < 0 or "&" in text or "*" in text:
        return load_document(text)
    parts, blocks, cursor = [], [], 0
    while True:
        marker = text.find("\n      m_Curve:\n", max(start, cursor), end)
        if marker < 0:
            break
        values = marker + len("\n      m_Curve:")
        parts.append(text[cursor:values] + " []\n")
        cursor = values + 1
        rows = []
        while match := _SCALAR_ROW.match(text, cursor, end):
            rows.append(dict(zip(_SCALAR_FIELDS, match.groups())))
            cursor = match.end()
        if not rows or not text.startswith("      m_PreInfinity:", cursor):
            return load_document(text)
        blocks.append(rows)
    if not blocks:
        return load_document(text)
    parts.append(text[cursor:])
    document = load_document("".join(parts))
    curves = document.get("AnimationClip", {}).get("m_FloatCurves", [])
    if len(curves) != len(blocks) or any(c.get("curve", {}).get("m_Curve") != [] for c in curves):
        return load_document(text)
    for curve, rows in zip(curves, blocks):
        curve["curve"]["m_Curve"] = rows
    return document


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


def asset_directories(assets):
    """Enumerate direct, regular entries. Never follow a junction out of Assets."""
    pending = [assets]
    while pending:
        directory = pending.pop()
        files, folders, skipped = set(), set(), 0
        with os.scandir(directory) as stream:
            for entry in stream:
                if entry.is_symlink() or (os.name == "nt" and
                        entry.stat(follow_symlinks=False).st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT):
                    skipped += 1
                elif entry.is_dir(follow_symlinks=False):
                    folders.add(entry.name)
                elif entry.is_file(follow_symlinks=False):
                    files.add(entry.name)
        yield directory, files, folders, skipped
        pending.extend(directory / name for name in sorted(folders, reverse=True))


def _guid_header(meta):
    with meta.open(encoding="utf-8-sig") as stream:
        match = GUID.search(stream.read(768))
    return match[1].lower() if match else None


class Project:
    def __init__(self, root, max_asset_bytes=DEFAULT_ASSET_BYTES, *, index=True):
        if max_asset_bytes < 1:
            raise ValueError("Asset byte limit must be positive")
        self.max_asset_bytes = max_asset_bytes
        self.clip_workers = 1
        self.strict = False
        self.root = project_root(root)
        self.assets = (self.root / "Assets").resolve()
        self.paths = {}
        self.dependencies = {}
        self.warnings = []
        self.cache = {}
        self._names = {}
        self._resolved = set()
        if not index:
            return
        metas = [folder / name for folder, files, _, _ in asset_directories(self.assets)
                 for name in sorted(files) if name.endswith(".meta") and name[:-5] in files]
        # Reading only the headers is I/O-bound. Ordered reduction keeps duplicate
        # identity errors deterministic, including on a cold file-system cache.
        with ThreadPoolExecutor(max_workers=6) as workers:
            keys = workers.map(_guid_header, metas) if len(metas) > 64 else map(_guid_header, metas)
            for meta, key in zip(metas, keys):
                if key:
                    if key in self.paths:
                        raise ValueError(f"Duplicate GUID {key}")
                    self.paths[key] = meta.with_suffix("")

    def relative(self, path):
        if path in self._names:
            return self._names[path]
        return self._checked_name(path)

    def _checked_name(self, path):
        resolved = path.resolve()
        if not resolved.is_relative_to(self.assets):
            raise ValueError("Input escapes Unity Assets/")
        name = resolved.relative_to(self.root).as_posix()
        self._names[path] = name
        return name

    def read(self, path):
        name = self._checked_name(path)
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
        if guid in self._resolved:
            return path
        meta = self.read(path.with_suffix(path.suffix + ".meta"))
        verified = GUID.search(meta.decode("utf-8-sig"))
        if not verified or verified[1].lower() != guid:
            raise ValueError(f"Source GUID changed while importing: {self.relative(path)}")
        self._resolved.add(guid)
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
                try:
                    body = source[mark.end():end]
                    row = animation_document(body.replace("\r\n", "\n")) if mark[1] == "74" else load_document(body)
                except (ValueError, yaml.YAMLError) as error:
                    raise ValueError(f"Invalid YAML in {self.relative(path)}#{mark[2]}: {error}") from error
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
    # Plain scenes have one owner per compile. Prefab instances must stay independent.
    docs = project.objects(path)
    if stack or path.suffix == ".prefab" or any(o.kind == "PrefabInstance" for o in docs.values()):
        docs = deepcopy(docs)
    else:
        return docs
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
