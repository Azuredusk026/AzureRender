"""Build a private lighting overlay for prepare_atrium_controls.py --asset-source."""
import argparse
import json
from pathlib import Path
import shutil
import struct
import tempfile


def bind_reflection(profile, layer):
    if (profile.get("class") != "fabric" or
            profile.get("nprDiffuse", {}).get("rampComposition") != "view-ramp-alpha"):
        raise ValueError("Expected a fabric profile with view-ramp-alpha")
    profile["environmentLighting"].update(
        reflection="scene", reflectionLayer=layer, specularModel="ggx-multiscatter-fit")
    if "r11g11b10-output" not in profile["features"]:
        profile["features"].append("r11g11b10-output")


def validate_layer(original, candidate, layer):
    """AZOA payloads are mip-major, then layer-major, with four bytes per texel."""
    if (len(original) < 48 or len(original) != len(candidate) or original[:48] != candidate[:48]
            or original[:8] != b"AZOA0001"):
        raise ValueError("Expected matching octahedral atlas headers")
    width, height, layers, mips = struct.unpack_from("<4I", original, 8)
    if not (0 < width == height <= 4096 and 0 <= layer < layers <= 256
            and 0 < mips <= width.bit_length()):
        raise ValueError("Invalid atlas dimensions or layer")
    offset = 48
    a, b = memoryview(original), memoryview(candidate)
    for mip in range(mips):
        stride = 4 * (width >> mip) ** 2
        start = offset + layer * stride
        end = offset + layers * stride
        if a[offset:start] != b[offset:start] or a[start + stride:end] != b[start + stride:end]:
            raise ValueError("Unrelated reflection layers changed")
        offset = end
    if offset != len(original):
        raise ValueError("Invalid atlas payload length")


def prepare(project, atlas, iris, destination):
    project = project.resolve(strict=True)
    destination = destination.resolve()
    if destination.exists() or destination.is_relative_to(project.parent):
        raise ValueError("Choose a new directory outside the source project")
    mounts = {m["name"]: m["path"] for m in json.loads(project.read_bytes())["mounts"]}

    def source(mount, relative):
        path = (project.parent / mounts[mount] / relative).resolve(strict=True)
        if not path.is_relative_to(project.parent):
            raise ValueError("Expected a local project asset")
        return path

    cloth_path = "linear-display-materials/material-4.azurematerial"
    iris_path = "linear-display-materials/material-11.azurematerial"
    atlas_path = "captured-3534.azoa"
    original = source("gi", atlas_path).read_bytes()
    payload = atlas.read_bytes()
    validate_layer(original, payload, 32)
    cloth = json.loads(source("candidate", cloth_path).read_bytes())
    bind_reflection(cloth["surface"]["materials"][0]["extras"]["azureRenderMaterial"], 32)
    iris_bytes = iris.read_bytes()
    eye = json.loads(iris_bytes)
    inputs = eye["surface"]["materials"][0]["extras"]["azureRenderMaterial"]["eyeSurface"]["lightingInputs"]
    frame = inputs.pop("mainRampFrame")
    if frame["node"] != "Bip001_Head" or eye != json.loads(source("candidate", iris_path).read_bytes()):
        raise ValueError("Expected only the authored head-frame binding to change")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        stage = Path(temporary) / "overlay"
        for mount, name, data in (
                ("gi", atlas_path, payload),
                ("candidate", iris_path, iris_bytes),
                ("candidate", cloth_path, (json.dumps(cloth, ensure_ascii=False, indent=2) + "\n").encode())):
            target = stage / mount / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            shutil.copyfile(source(mount, name + ".azmeta"), target.with_name(target.name + ".azmeta"))
        stage.rename(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("project", "atlas", "iris", "destination"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    prepare(args.project, args.atlas, args.iris, args.destination)
