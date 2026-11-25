"""Rebuild the thirteen material-only candidates from a fingerprinted playable room."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[6] / "tools"))
from convert_material_semantics import modulate_constant_emission, read_asset, write_asset


def rebuild(assets, destination, records):
    if destination.exists():
        raise ValueError("Choose a new output directory")
    sources = sorted(assets.glob("sweets-*.glb"))
    if {p.name for p in sources} != set(records):
        raise ValueError("The input models differ from the registered set")
    with TemporaryDirectory(dir=destination.parent) as temp:
        staged = Path(temp) / "candidate"
        staged.mkdir()
        for path in sources:
            identity = records[path.name]
            if sha256(path.read_bytes()).hexdigest() != identity["before"]:
                raise ValueError(f"Unexpected source model {path.name}")
            model, binary = read_asset(path)
            material, = model["materials"]
            model["materials"] = [modulate_constant_emission(material)]
            output = staged / path.name
            write_asset(output, model, binary)
            if sha256(output.read_bytes()).hexdigest() != identity["after"]:
                raise ValueError(f"Unexpected converted model {path.name}")
        staged.rename(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    receipt = json.loads(Path(__file__).with_name("results.json").read_bytes())
    rebuild(args.assets, args.destination, receipt["models"])
