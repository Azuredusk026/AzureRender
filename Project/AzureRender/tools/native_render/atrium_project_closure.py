"""Remove only unreachable source assets from a verified local evaluation."""

from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import PurePosixPath
import re
import struct

from .atrium_evaluation_entry import valid_key
from .atrium_lighting_profile import digest, read, require

PROJECT = "project/neutral.azureproject"
OMIT = {".glb", ".gltf", ".dds", ".png", ".azurematerial"}
TEXT = {".azurematerial", ".azurelevel", ".lua", ".json", ".azureproject", ".azmeta"}
ASSET_ID = re.compile(r"\b[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}\b", re.I)
MOUNT_PATH = re.compile(r"([\w-]+):/([\w+\-./]+)")


def model(path, binary):
    if not binary:
        return read(path)
    with path.open("rb") as stream:
        magic, version, size, length, chunk = struct.unpack("<4sIII4s", stream.read(20))
        require(magic == b"glTF" and version == 2 and size == path.stat().st_size
                and chunk == b"JSON" and length <= size-20, "Invalid GLB document")
        return json.loads(stream.read(length))


def linked_model_files(name, doc):
    for part in doc.get("buffers", []) + doc.get("images", []):
        uri = part.get("uri")
        if uri is None or uri.startswith("data:"):
            continue
        relative = PurePosixPath(uri)
        key = (PurePosixPath(name).parent / relative).as_posix()
        require(str(relative) == uri and bool(relative.parts) and not relative.is_absolute()
                and valid_key(key) and "%" not in uri, "Unsupported external asset path")
        yield key


def dependencies(files, roots):
    """Walk explicit project references, UUIDs, mount paths and glTF external data."""
    require(PROJECT in files and all(valid_key(k) and k.startswith("project/") for k in files)
            and len({k.casefold() for k in files}) == len(files), "Ambiguous project inputs")
    project = read(files[PROJECT])
    mounts = {item["name"]: item["path"] for item in project["mounts"]}
    require(len(mounts) == len(project["mounts"]) and all(valid_key("project/"+p) for p in mounts.values()),
            "Invalid asset mounts")
    identifiers = {}
    metadata = [k for k in files if k.endswith(".azmeta")]

    def identify(name):
        return read(files[name])["id"].lower(), name.removesuffix(".azmeta")

    with ThreadPoolExecutor(max_workers=4) as readers:
        for uid, target in readers.map(identify, metadata):
            # A baseline can retain sidecars for removed variants. Keep their
            # IDs in the lookup so an actual reference fails on the missing file.
            require(uid not in identifiers, "Duplicate asset metadata")
            identifiers[uid] = target
    pending = set(roots) | {PROJECT}
    seen = set()
    while pending:
        name = pending.pop()
        if name in seen:
            continue
        require(name in files, f"Missing source dependency {name}")
        seen.add(name)
        if name+".azmeta" in files:
            pending.add(name+".azmeta")
        suffix = PurePosixPath(name).suffix.lower()
        if suffix in {".glb", ".gltf"}:
            doc = model(files[name], suffix == ".glb")
            pending.update(linked_model_files(name, doc))
        if suffix in TEXT or suffix == ".gltf":
            text = files[name].read_text(encoding="utf-8-sig")
            for uid in ASSET_ID.findall(text):
                if uid.lower() in identifiers:
                    pending.add(identifiers[uid.lower()])
            for mount, path in MOUNT_PATH.findall(text):
                if mount in mounts:
                    pending.add("project/"+mounts[mount]+"/"+path)
    return seen


def permitted_omissions(files, pinned):
    """Conservatively protect unknown formats, paired sidecars and explicit overrides."""
    content = {key for key in files if not key.endswith(".azmeta")}
    roots = set(pinned) | {k for k in content if PurePosixPath(k).suffix not in OMIT}
    reachable = dependencies(files, roots)
    return sorted(set(files)-reachable)


def restrict(files, lab, signature, pinned):
    path = lab / "closure.json"
    require(path.resolve().parent == lab.resolve() and digest(path) == signature,
            "Unverified project dependency selection")
    profile = read(path)
    manifest = lab / "input.json"
    require(manifest.resolve().parent == lab.resolve() and digest(manifest) == profile.get("manifest"),
            "Selection belongs to a different staging manifest")
    project = {k: p for k, (p, _) in files.items() if k.startswith("project/")}
    omitted = profile["omitted"]
    require(profile["schemaVersion"] == 1 and sorted(set(omitted)) == omitted
            and set(omitted).issubset(permitted_omissions(project, pinned)),
            "Unverified or required source omitted")
    excluded = set(omitted)
    require(all((k in excluded) == (k+".azmeta" in excluded) for k in project if k+".azmeta" in project),
            "Asset and metadata must stay together")
    return {k: v for k, v in files.items() if k not in excluded}
