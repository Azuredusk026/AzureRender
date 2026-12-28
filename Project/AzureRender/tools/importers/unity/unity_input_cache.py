"""Content-checked local checkpoint for an expensive, unexpanded Unity scene."""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
from pathlib import Path
import tempfile

import unity_source
from unity_source import Object, Project

_MAGIC = b"AzureRender.UnitySceneInput/1\n"


def _restore(path, key, payload):
    metadata, _, raw = payload.partition(b"\n")
    if metadata != key + b" " + sha256(raw).hexdigest().encode("ascii"):
        return None
    result = {}
    try:
        for name, kind, stripped, values in json.loads(raw):
            if (not isinstance(name, str) or not name.removeprefix("-").isdigit() or name in result
                    or not isinstance(kind, str) or type(stripped) is not bool or not isinstance(values, dict)):
                return None
            result[name] = Object(kind, values, path, name, stripped)
    except (TypeError, ValueError, RecursionError):
        return None
    return result or None


def prime(project, scene, destination):
    """Only the syntax tree is reusable. Dependencies, prefab expansion and outputs remain live."""
    scene = Path(scene).resolve(strict=True)
    file = Path(destination)
    if (file.is_symlink() or file.resolve().is_relative_to(project.assets)
            or not file.parent.is_dir() or scene.suffix != ".unity"):
        raise ValueError("Expected a scene cache outside Unity Assets")
    parser = sha256(Path(unity_source.__file__).read_bytes())
    parser.update(project.read(scene))
    key = parser.hexdigest().encode("ascii")
    if file.exists():
        if not file.is_file() or file.stat().st_size > project.max_asset_bytes * 2:
            raise ValueError("Invalid scene cache file")
        raw = file.read_bytes()
        if not raw.startswith(_MAGIC):
            raise ValueError("Scene cache path is occupied")
        data = _restore(scene, key, raw[len(_MAGIC):])
        if data is not None:
            project.cache[scene] = data
            return True
    data = project.objects(scene)
    rows = [[k, v.kind, v.stripped, v.data] for k, v in data.items()]
    raw = json.dumps(rows, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8")
    header = _MAGIC + key + b" " + sha256(raw).hexdigest().encode("ascii") + b"\n"
    if len(header) + len(raw) > project.max_asset_bytes * 2:
        raise ValueError("Scene cache exceeds size limit")
    with tempfile.NamedTemporaryFile(dir=file.parent, delete=False) as tmp:
        staging = Path(tmp.name)
        tmp.write(header)
        tmp.write(raw)
    try:
        staging.replace(file)
    finally:
        staging.unlink(missing_ok=True)
    return False


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("scene", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    project = Project(args.root, index=False)
    hit = prime(project, project.root / args.scene, args.destination)
    print("Reused" if hit else "Parsed", len(next(iter(project.cache.values()))), "objects")
