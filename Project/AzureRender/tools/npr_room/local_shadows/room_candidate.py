"""Stage the reviewed jacket and fill in a fresh, publication-compatible room."""
import argparse
from copy import deepcopy
import hashlib
import json
import os
from pathlib import Path
import shutil
import tempfile

from ..catalog_storage import publish_directory
from ..launch_room_bundle import linked_media, prepare, sha
from ..publish_room import exact, read, require, validate, write
from ..room_local_shadows import influence
from ..room_relight import encode
from .desk_fill import candidate


def merged_level(base, reviewed, config):
    """Use the reviewed projection only on the fill, retaining the production key light."""
    def find(scene, group, key):
        item, = (row for row in scene[group] if row["id"] == config[key])
        return item

    shadow = "azure.object-shadow"
    scene = deepcopy(base)
    lamp = find(scene, "nodes", "lamp")["components"]
    require(shadow not in lamp, "Unexpected production key shadow")
    template = find(reviewed, "nodes", "lamp")["components"][shadow]
    anchor = find(scene, "nodes", "bounce")["components"]["azure.transform"]["data"]["translation"]
    shape = find(scene, "lights", "bounce")["shape"]
    require("influenceBox" not in shape, "Unexpected production fill volume")
    shape["influenceBox"] = influence(anchor, config["box"])
    result = candidate(scene, config, True, template=template)
    for group in ("nodes", "lights"):
        require(find(result, group, "bounce") == find(reviewed, group, "bounce"),
                "Reviewed fill differs from the production recipe")
    # Both lights share the original time-of-day control. Each box fades
    # quadratically over extent * (1 - threshold) / 2 along the shared axis.
    split = config["roomCandidate"]["fillSplit"]
    upper = deepcopy(find(base, "lights", "bounce"))
    upper["id"] = split["upperId"]
    require(all(light["id"] != upper["id"] for light in result["lights"]), "Repeated upper fill")
    lower = find(result, "lights", "bounce")
    extent = 2 * lower["radius"]
    require(0 < split["fade"] <= extent / 2 and 0 < split["overlap"] < 2 * split["fade"],
            "Invalid fill transition")
    center = extent - split["overlap"] / 2
    for light, side in ((upper, -1), (lower, 1)):
        box = influence(anchor, dict(rows=[[1, 0, 0], split["normal"], [0, 0, 1]],
                                     extent=[extent] * 3, offset=[0, side * center - split["offset"], 0]))
        box["falloffThreshold"] = 1 - 2 * split["fade"] / extent
        light["shape"]["influenceBox"] = box
    result["lights"].append(upper)
    return result


def digest(items):
    return hashlib.sha256(json.dumps(items, sort_keys=True).encode()).hexdigest()


def paired_files(package, pins):
    files = {item["target"]: item["sha256"] for item in package["files"]}
    resources = {name: h for name, h in files.items() if name.startswith("resources/")}
    require(files[package["player"]] == pins["player"] and digest(resources) == pins["resources"],
            "Expected the verified spotlight Player and matching resources")
    return files


def prepare_pair(manifest, player, bundle, expected_manifest, pins):
    """Create an isolated session using the Player's sibling resources/shaders."""
    require(not bundle.exists() and not bundle.is_symlink(), "Use a new runtime directory")
    player = player.resolve(strict=True)
    require(sha(manifest) == expected_manifest, "Wrong base bundle")
    package = read(manifest)
    package["roots"]["paired"] = str(bundle / "inputs")
    package["defaultSession"] = str(bundle / "session")
    with tempfile.TemporaryDirectory(dir=bundle.parent) as temp:
        root = Path(temp) / "paired"
        for record in package["files"]:
            target = record["target"]
            if target == package["player"]:
                source = player
            elif target.startswith("resources/shaders/"):
                source = exact(player.parent, target)
            else:
                continue
            dst = exact(root / "inputs", target)
            dst.parent.mkdir(parents=True, exist_ok=True)
            os.link(source, dst)
            record.update(root="paired", source=target, sha256=sha(dst))
        paired_files(package, pins)
        write(root / "room-private-lock.json", package)
        publish_directory(root, bundle)
    prepare(bundle / "room-private-lock.json", bundle / "session")


def stage(base, reviewed, bundle, output, *, pair_from=None):
    config = read(Path(__file__).resolve().parents[1] / "local-shadows.json")
    require(config["schemaVersion"] == 1, "Unsupported room recipe")
    pins = config["roomCandidate"]
    level, jacket = "assets/room.azurelevel", "assets/heroine/jacket.glb"
    index = ".project-lock.json"
    require(not output.exists() and not output.is_symlink(), "Use a new candidate directory")
    require(output.resolve() == output and bundle.resolve() == bundle, "Redirected candidate path")
    for folder in (base, reviewed, bundle):
        require(not output.is_relative_to(folder) and not folder.is_relative_to(output),
                "Candidate must be separate from its inputs")
    if pair_from:
        require(not any(bundle.is_relative_to(path) for path in (base, reviewed)),
                "Runtime must be separate from project inputs")
    require(sha(exact(base, index)) == pins["baseLock"], "Unreviewed base project")
    lock = read(base / index)
    for name, key in ((level, "level"), (jacket, "jacket")):
        require(sha(exact(reviewed, name)) == pins[key], "Unreviewed room input")
        require(sha(exact(base, name)) == lock["files"][name], "Base asset changed")
    scene = merged_level(read(base / level), read(reviewed / level), config)

    manifest = bundle / "room-private-lock.json"
    session = bundle / "session"
    if pair_from:
        prepare_pair(*pair_from, bundle, lock["manifestSHA256"], pins)
    require(session.is_dir(), "Prepare the paired runtime first")
    package = prepare(manifest, session)
    files = paired_files(package, pins)
    inventory = {name[5:]: h for name, h in files.items() if name.startswith("room/assets/")}
    lock["manifestSHA256"] = sha(manifest)
    lock["files"][jacket] = pins["jacket"]
    raw = encode(scene)
    lock["files"][level] = hashlib.sha256(raw).hexdigest()
    inventory.update(lock["files"])
    require(digest(inventory) == pins["assetDigest"], "Unexpected merged asset inventory")

    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        root = Path(temp) / "candidate"
        room = root / "room"
        room.mkdir(parents=True)
        for name in (*inventory, "project.azureproject"):
            dst = exact(room, name)
            dst.parent.mkdir(parents=True, exist_ok=True)
            if name == level:
                dst.write_bytes(raw)
                continue
            src = exact(reviewed if name == jacket else base, name)
            if linked_media(Path("room") / name):
                os.link(src, dst)
            else:
                shutil.copyfile(src, dst)
        write(room / index, lock)
        shutil.copytree(session / "runtime", root / "runtime")
        dlls = {Path(k).name: h for k, h in files.items()
                if k.startswith("runtime/bin/") and k.lower().endswith(".dll")}
        spec = dict(playerSHA256=pins["player"], resourceDigest=pins["resources"],
                    manifestSHA256=sha(manifest), projectLockSHA256=sha(room / index),
                    levelSHA256=lock["files"][level], assetCount=len(inventory),
                    assetDigest=pins["assetDigest"], dlls=dlls,
                    markerSHA256=files["runtime/share/AzureRender/runtime-build.json"])
        write(root / "inventory.json", inventory)
        write(root / "combo.json", spec)
        validate(root, bundle)
        publish_directory(root, output)
    return spec


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("base", "reviewed", "bundle", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--pair-from", type=Path, nargs=2, metavar=("MANIFEST", "PLAYER"))
    args = parser.parse_args()
    print(json.dumps(stage(args.base.resolve(), args.reviewed.resolve(), args.bundle.absolute(),
                           args.output.absolute(), pair_from=args.pair_from), indent=2))
