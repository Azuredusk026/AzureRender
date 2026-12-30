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
            found = set(_references(file, candidates, progress))
            pending.extend(found)
            retained.update(found)
            candidates.difference_update(found)
            if not candidates:
                break
    return sorted(retained - set(pinned))


def select_examples(public, game, keep, include, progress):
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
    return dict(schemaVersion=1, pinned=pinned, referenced=referenced, omitted=omitted,
                omittedFiles=len(sizes), omittedBytes=sum(sizes))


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
    game = (file for name, (file, _) in actual.items() if name.startswith("game/"))
    if _reachable(game, groups, roots, pinned, progress) != referenced:
        raise ValueError("Public example references differ from selection")


def write_catalog(share):
    public = share / "assets_public"
    roots = example_roots(file.relative_to(public).as_posix() for file, _ in walk_files(public))
    (share / "tools/public-examples.json").write_text(
        json.dumps(dict(schemaVersion=1, roots=roots), ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path, required=True, help="Installed AzureRender share directory")
    write_catalog(parser.parse_args().catalog)
