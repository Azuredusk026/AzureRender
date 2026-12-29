"""Mount the verified smalltalk_05 animation delivery in the current playable room."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import HEROINE_PARTS, copy_room_asset


BASE_CONTROLLER_SHA256 = "a3eb94980e0f1adc53e130599ea0995aa1408a989892b682b68f002bf942b5f1"


def merge_controller(room, baseline, issued):
    merged = subprocess.run(["git", "merge-file", "--stdout", room, baseline, issued], capture_output=True)
    if merged.returncode:
        raise ValueError(f"Room and issued animation changes conflict or cannot be merged: {merged.returncode}")
    return merged.stdout


def stage(room, baseline, issued, proof, output):
    if output.exists() or any(output.resolve().is_relative_to(p.resolve()) for p in (room, baseline, issued)):
        raise ValueError("Expected a fresh destination outside all input rooms")
    delivery = json.loads(proof.read_bytes())
    layers = issued / "penguin-layer-receipt.json"
    sources = json.loads(layers.read_bytes())
    if delivery["sources"] != sources or set(delivery["parts"]) != set(HEROINE_PARTS):
        raise ValueError("Animation receipt or character parts differ from the verified delivery")
    script = Path("assets/pomodoro.lua")
    if digest(issued / script) != sources["script"]:
        raise ValueError("Issued controller differs from the verified animation receipt")
    if digest(baseline / script) != BASE_CONTROLLER_SHA256:
        raise ValueError("Expected the production room controller used to assemble this delivery")
    for part, hashes in delivery["parts"].items():
        model = Path("assets/heroine") / (part + ".glb")
        if (digest(room / model) != hashes["input"] or digest(baseline / model) != hashes["input"]
                or digest(issued / model) != hashes["delivered"]):
            raise ValueError(f"Unexpected model in the fifth talk delivery: {part}")
        if part != "face" and hashes["input"] != hashes["delivered"]:
            raise ValueError(f"Unexpected replacement of a second character model: {part}")
    merged = merge_controller(room / script, baseline / script, issued / script)
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        target = Path(folder) / "room"
        shutil.copytree(room, target, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        face = Path("assets/heroine/face.glb")
        staged_face = Path(folder) / "face.glb"
        shutil.copyfile(issued / face, staged_face)
        staged_face.replace(target / face)
        (target / script).write_bytes(merged)
        shutil.copyfile(layers, target / layers.name)
        write(target / "penguin-room-integration-receipt.json", dict(
            group="smalltalk_05", deliverySHA256=digest(proof), baselineControllerSHA256=digest(baseline / script),
            previousControllerSHA256=digest(room / script), issuedControllerSHA256=sources["script"],
            controllerSHA256=digest(target / script), faceSHA256=digest(target / face),
            levelSHA256=digest(target / "assets/room.azurelevel"), parts=delivery["parts"],
        ))
        publish_directory(target, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("room", "baseline", "issued", "proof", "output"):
        parser.add_argument("--" + arg, type=Path, required=True)
    stage(**vars(parser.parse_args()))
