"""Prepare local assets only. Keep Epic source material out of Git and public packages."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path

import dunes
import locomotion

PROJECT = Path(__file__).resolve().parents[1]
SOURCE = PROJECT.parent / "Core3CShowcase" / "assets"
MANNY = "8af0455078e91c31e62147096d372baf4338c438a17ad7382ba52b690fe60679"


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def as_json(obj) -> bytes:
    return (json.dumps(obj, indent=2, ensure_ascii=False) + "\n").encode()


def prepare():
    mesh = SOURCE / "manny.glb"
    if not mesh.is_file() or sha(mesh.read_bytes()) != MANNY:
        raise ValueError(f"Missing or incompatible local UE mannequin at {mesh}")
    graph = (SOURCE / "manny.json").read_bytes()
    products = {"bed.glb": dunes.build(), "manny.glb": locomotion.character(mesh),
                "manny.json": as_json(locomotion.graph(json.loads(graph)))}
    manifest = PROJECT / "local-assets.json"
    previous = json.loads(manifest.read_bytes())["outputs"] if manifest.exists() else {}
    assets = PROJECT / "assets"
    assets.mkdir(exist_ok=True)
    outputs = {name: sha(data) for name, data in products.items()}
    for name, digest in outputs.items():
        target = assets / name
        if target.exists() and sha(target.read_bytes()) not in (digest, previous.get(name)):
            raise ValueError(f"Preserving locally modified asset {target}")
    for name, data in products.items():
        target = assets / name
        if not target.exists() or sha(target.read_bytes()) != outputs[name]:
            target.write_bytes(data)
    manifest.write_bytes(as_json(dict(schemaVersion=1, source="Core3CShowcase",
                                      inputs={"manny.glb": MANNY, "manny.json": sha(graph)}, outputs=outputs)))
    print("Local assets ready", assets)


if __name__ == "__main__":
    prepare()
