"""Receive the original dialogue and option interface in a previously assembled playable room."""
import argparse
import json
from pathlib import Path
import re
import shutil
import tempfile

from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.penguin_delivery import merge_controller
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset


def stage(room, baseline, issued, inputs, output):
    if output.exists() or any(output.resolve().is_relative_to(p.resolve()) for p in (room, baseline, issued)):
        raise ValueError("Expected a fresh room outside all delivery inputs")
    proof = json.loads(inputs.read_bytes())
    source = proof["staged"]["room"]
    script, document = Path("assets/pomodoro.lua"), Path("assets/timer.rml")
    for key, file in (("script", script), ("document", document), ("project", "project.azureproject"),
                      ("face", "assets/heroine/face.glb"), ("level", "assets/room.azurelevel")):
        if digest(issued / file) != source[key]:
            raise ValueError(f"Dialogue delivery differs from its recorded {key}")
        if key in {"project", "level", "face"} and digest(room / file) != source[key]:
            raise ValueError(f"Incompatible playable room {key}")
    if digest(room / document) != digest(baseline / document):
        raise ValueError("Room controls changed since the dialogue integration baseline")
    for pattern in (r'\bdata-action="([^"]+)"', r'\bid="([^"]+)"'):
        current, delivered = [re.findall(pattern, (p / document).read_text(encoding="utf-8"))
                              for p in (room, issued)]
        if not set(current) <= set(delivered) or len(delivered) != len(set(delivered)):
            raise ValueError("Missing or duplicate controls in the delivered room interface")
    program = merge_controller(room / script, baseline / script, issued / script)
    receipt_name = "opening-story-room-receipt.json"
    previous = json.loads((room / receipt_name).read_bytes())
    receipt = json.loads((issued / receipt_name).read_bytes())
    if previous["chaptersSHA256"] != receipt["chaptersSHA256"] or receipt["dialogueImages"] != proof["images"]:
        raise ValueError("The room story program or dialogue sprite identities differ")
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        target = Path(folder) / "room"
        shutil.copytree(room, target, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        (target / script).write_bytes(program)
        shutil.copyfile(issued / document, target / document)
        for name, image in receipt["dialogueImages"].items():
            if name != Path(name).name or not name.endswith(".png") or digest(issued / "assets" / name) != image["sha256"]:
                raise ValueError(f"Unexpected source dialogue sprite: {name}")
            destination = target / "assets" / name
            if destination.exists():
                raise ValueError(f"Dialogue sprite already mounted: {name}")
            shutil.copyfile(issued / "assets" / name, destination)
            metadata = issued / "assets" / (name + ".azmeta")
            if metadata.is_file():
                shutil.copyfile(metadata, destination.with_suffix(".png.azmeta"))
        receipt.update(scriptSHA256=digest(target / script), documentSHA256=digest(target / document))
        write(target / receipt_name, receipt)
        write(target / "dialogue-room-integration-receipt.json", dict(
            sourceCommit=proof["source"], inputsSHA256=digest(inputs), previousControllerSHA256=digest(room / script),
            previousDocumentSHA256=digest(room / document), roomReceiptSHA256=digest(target / receipt_name),
            chapterSHA256=receipt["chaptersSHA256"], images=receipt["dialogueImages"]))
        publish_directory(target, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for key in ("room", "baseline", "issued", "inputs", "output"):
        cli.add_argument("--" + key, type=Path, required=True)
    stage(**vars(cli.parse_args()))
