"""Stage the existing captured-accessory import on a frozen or animated character model."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory


def stage(engine, catalogs, frame, character, destination, preserve_skeleton=False):
    if destination.exists():
        raise FileExistsError(destination)
    sys.path.insert(0, str(engine.resolve()))
    from tools.build_face_sdf import parse_glb, write_glb
    from tools.npr_room.captured_accessories import install
    document, binary = parse_glb(character)
    sources = [item.get("uri", "") for key in ("buffers", "images") for item in document.get(key, [])]
    if any(uri and not uri.startswith("data:") for uri in sources):
        raise ValueError("Stage a character GLB with embedded source buffers and images")
    existing = {n.get("name") for n in document["nodes"]}
    with TemporaryDirectory(dir=destination.parent) as temp:
        project = Path(temp) / "heroine"
        project.mkdir()
        proof = install(frame, document, catalogs / "static-mesh-catalog/mesh-catalog.json",
                        catalogs / "image-catalog/image-catalog.json", project)
        if not proof["count"]:
            raise ValueError("Source frame has no active rigid accessories on this skeleton")
        for attachment in proof["attachments"]:
            if document["nodes"][attachment["node"]]["name"] in existing:
                raise ValueError(f"Accessory already present: {attachment['path']}")
        if preserve_skeleton:
            if proof["count"] != 1:
                raise ValueError("Expected one newly staged accessory for the registered character")
            sys.path.insert(0, str(Path(__file__).resolve().parents[6] / "tools"))
            from bind_attachment_to_joint import bind
            name = proof["attachments"][0]["path"].rsplit("/", 1)[-1]
            document, binary = bind(document, binary, project, name)
            proof["carrierNode"] = proof["attachments"][0]["parent"]
        output = project / character.name
        write_glb(output, document, binary)
        proof["characterSHA256"] = hashlib.sha256(character.read_bytes()).hexdigest()
        proof["outputSHA256"] = hashlib.sha256(output.read_bytes()).hexdigest()
        proof["clips"] = len(document.get("animations", []))
        (project / "mount.json").write_text(json.dumps(proof, indent=2), encoding="utf8")
        project.rename(destination)
    return proof


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("engine", "catalogs", "frame", "character", "destination"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--preserve-skeleton", action="store_true")
    args = parser.parse_args()
    stage(args.engine, args.catalogs, args.frame, args.character, args.destination, args.preserve_skeleton)
