"""Opt-in filtering for self-contained projects in the public asset mount."""

from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re

if __package__:
    from .game_delivery import check_relative, walk_files
else:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    try:
        from game_delivery import check_relative, walk_files
    finally:
        sys.path.pop(0)


def _canonical(names):
    """Archive spelling is exact, including case. No aliases on Windows."""
    if not isinstance(names, list):
        raise ValueError("Expected a list of public example roots")
    for name in names:
        check_relative(name)
        if any(ord(c) < 32 for c in name):
            raise ValueError(f"Invalid public example root: {name!r}")
    if len({name.casefold() for name in names}) != len(names):
        raise ValueError("Duplicate public example root")
    return sorted(names)


def _owner(name, roots):
    # Look up ancestors without treating 'game' as a prefix of 'gameplay'.
    while "/" in name:
        name = name.rsplit("/", 1)[0]
        if name in roots:
            return name
    return None


def example_roots(names):
    """Nested descriptors move with the outermost project that owns them."""
    roots = _canonical([name.rsplit("/", 1)[0] for name in names
                        if name.casefold().endswith("/project.azureproject")])
    known = set(roots)
    return [root for root in roots if not _owner(root, known)]


_UNICODE_ESCAPE = re.compile(r"(?:\\u[0-9a-fA-F]{4})+")
_SEPARATORS = re.compile(r"/+(?:\./+)*")


def _references(file, candidates, progress):
    """Stream literal mount references, including JSON and Windows spelling.

    The reader only proves inclusion. Scripts that construct a path at runtime
    require explicit pins. Keep the entire set on ambiguous parent traversal.
    """
    window = 12 * (max(map(len, candidates)) + 64)
    overlap = b""
    with file.open("rb") as stream:
        while data := stream.read(256 * 1024):
            progress.poll()
            block = overlap + data
            overlap = block[-window:]
            if b"assets_public" not in block.lower() and b"\\u" not in block:
                continue
            text = block.decode("utf-8", "ignore")
            if "\\u" in text:
                text = _UNICODE_ESCAPE.sub(lambda match: json.loads('"' + match[0] + '"'), text)
            text = _SEPARATORS.sub("/", text.replace("\\", "/")).casefold()
            if "assets_public/" not in text:
                continue
            if "../" in text:
                yield from candidates
                return
            for root in candidates:
                if "assets_public/" + root.casefold() + "/" in text:
                    yield root


def _reachable(game_files, groups, roots, pinned, progress):
    # The game, shared assets, and pins seed a work list. An unreferenced cycle
    # of examples must not pull itself into the release.
    pending = [None, *pinned]
    retained = set(pinned)
    candidates = set(roots) - retained
    while pending and candidates:
        owner = pending.pop()
        sources = groups[owner] if owner else (*game_files, *groups[None])
        for file in sources:
            if file.suffix.casefold() in {".exr", ".jpg"} and "studiolights" in file.parts:
                continue
            found = set(_references(file, candidates, progress))
            pending.extend(found)
            retained.update(found)
            candidates.difference_update(found)
            if not candidates:
                break
    return sorted(retained - set(pinned))


_WORLD_ROOT = "studiolights/world"
_WORLD_CATALOG = _WORLD_ROOT + "/catalog.json"


def _world_references(sources, progress):
    """Return the scene IDs. A literal public path or dynamic script keeps the full library."""
    required = set()
    dynamic = False
    for file in sources:
        progress.poll()
        ext = file.suffix.casefold()
        if ext in {".exr", ".jpg", ".png", ".wav", ".otf", ".ttf", ".spv"}:
            continue
        if any(_references(file, [_WORLD_ROOT], progress)):
            dynamic = True
        if ext not in {".azurelevel", ".azscene", ".lua", ".cs", ".json"}:
            continue
        data = file.read_bytes()
        if b"studioLight" not in data and b"\\u" not in data:
            continue
        if ext in {".lua", ".cs", ".json"}:
            dynamic |= b"studioLight" in data
            continue
        if ext == ".azscene":
            worlds = [json.loads(line.split(None, 1)[1]) for line in data.splitlines()
                      if line.strip().split(None, 1)[:1] == [b"worldEnvironment"]]
        else:
            worlds = [json.loads(data).get("renderSettings", {}).get("worldEnvironment", {})]
        for world in worlds:
            key = world.get("studioLight", "")
            if not isinstance(key, str):
                raise ValueError(f"Invalid studio light in {file}")
            if key:
                required.add(key)
    return required, dynamic


def _world_selection(public, sources, progress):
    """Build an independent catalog. Only copy images and previews it can resolve."""
    if _WORLD_CATALOG not in public:
        return set(), None
    required, dynamic = _world_references(sources, progress)
    catalog = json.loads(public[_WORLD_CATALOG].read_bytes())
    selected = [row for row in catalog["worlds"] if row["id"] in required]
    missing = required.difference(row["id"] for row in selected)
    if missing:
        raise ValueError(f"Unknown studio lights: {sorted(missing)}")
    retained = set()
    for row in selected:
        path = _WORLD_ROOT + "/" + row["image"]
        preview = _WORLD_ROOT + "/previews/" + row["id"] + ".exr"
        if (path not in public or preview not in public or
                public[path].stat().st_size != row["bytes"]):
            raise ValueError(f"Incomplete studio light: {row['id']}")
        retained.update((path, preview))
        if row.get("sphereSha256"):
            sphere = _WORLD_ROOT + "/previews/" + row["id"] + ".png"
            if sphere not in public:
                raise ValueError(f"Incomplete studio sphere: {row['id']}")
            retained.add(sphere)
    if dynamic or len(selected) == len(catalog["worlds"]):
        return set(), None
    if not retained:
        return {_WORLD_ROOT}, None
    omitted = {name for name in public if name.startswith(_WORLD_ROOT + "/")} - retained
    return omitted, dict(catalog, worlds=selected)


def select_public_assets(public, game, keep, include, progress):
    inventory = {}
    for file, size in walk_files(public, include):
        progress.poll()
        inventory[file.relative_to(public).as_posix()] = size
    roots = set(example_roots(inventory))
    pinned = _canonical(list(keep))
    missing = set(pinned) - roots
    if missing:
        raise ValueError(f"Unknown public example roots: {sorted(missing)}")
    groups = defaultdict(list)
    for name in inventory:
        groups[_owner(name, roots)].append(public / name)
    referenced = _reachable((file for file, _ in walk_files(game)), groups, roots, pinned, progress)
    omitted = sorted(roots.difference(pinned, referenced))
    sizes = [inventory[file.relative_to(public).as_posix()] for root in omitted for file in groups[root]]
    report = dict(schemaVersion=1, pinned=pinned, referenced=referenced, omitted=omitted,
                  omittedFiles=len(sizes), omittedBytes=sum(sizes))
    shared = {file.relative_to(public).as_posix(): file for owner, files in groups.items()
              if owner not in omitted for file in files}
    sources = [file for file, _ in walk_files(game)]
    sources.extend(file for name, file in shared.items() if not name.startswith(_WORLD_ROOT + "/"))
    skip, catalog = _world_selection(shared, sources, progress)
    return report, set(omitted) | skip, catalog


def verify_examples(report, actual, progress):
    """Verify the decision against hash-checked files, independent of the SDK."""
    if not isinstance(report, dict) or type(report.get("schemaVersion")) is not int or report["schemaVersion"] != 1:
        raise ValueError("Unsupported public example report")
    for field in ("pinned", "referenced", "omitted"):
        if _canonical(report.get(field)) != report[field]:
            raise ValueError("Noncanonical public example report")
    pinned, referenced, omitted = (report[key] for key in ("pinned", "referenced", "omitted"))
    kept = sorted(pinned + referenced)
    roots = set(_canonical(kept + omitted))
    if any(_owner(name, roots) for name in roots):
        raise ValueError("Overlapping public example roots")
    for field in ("omittedFiles", "omittedBytes"):
        value = report.get(field)
        if type(value) is not int or not 0 <= value < 2**64 or (not omitted and value):
            raise ValueError("Invalid public example totals")
    if report["omittedFiles"] < len(omitted):
        raise ValueError("Missing omitted example descriptors")
    prefix = "share/AzureRender/assets_public/"
    public = {name[len(prefix):]: file for name, (file, _) in actual.items() if name.startswith(prefix)}
    if example_roots(public) != kept:
        raise ValueError("Public example descriptors differ from selection")
    groups = defaultdict(list)
    excluded = {root.casefold() for root in omitted}
    for name, file in public.items():
        if _owner(name.casefold(), excluded):
            raise ValueError(f"Omitted public example in package: {name}")
        groups[_owner(name, roots)].append(file)
    game = [file for name, (file, _) in actual.items() if name.startswith("game/")]
    if _reachable(game, groups, roots, pinned, progress) != referenced:
        raise ValueError("Public example references differ from selection")
    sources = game + [file for name, file in public.items() if not name.startswith(_WORLD_ROOT + "/")]
    if _WORLD_CATALOG in public:
        unused, _ = _world_selection(public, sources, progress)
        if unused:
            raise ValueError("Unreferenced studio lights in filtered package")
    elif _world_references(sources, progress)[0]:
        raise ValueError("Missing studio light catalog")


def write_catalog(share):
    public = share / "assets_public"
    roots = example_roots(file.relative_to(public).as_posix() for file, _ in walk_files(public))
    (share / "tools/public-examples.json").write_text(
        json.dumps(dict(schemaVersion=1, roots=roots), ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path, required=True, help="Installed AzureRender share directory")
    write_catalog(parser.parse_args().catalog)
