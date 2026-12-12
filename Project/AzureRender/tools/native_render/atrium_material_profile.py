"""Build a material and light overlay for an independent atrium project."""
import argparse
import copy
import json
import math
from pathlib import Path
import struct


PROFILE = Path(__file__).with_name("atrium-material-profile.json")


def value(fields, key, maximum):
    number = fields[key]
    if type(number) not in (float, int) or not math.isfinite(number) or not 0 <= number <= maximum:
        raise ValueError(f"Invalid {key} (expected 0..{maximum})")
    return number


def lighting(level, profile):
    result = copy.deepcopy(level)
    bloom = profile["bloom"]
    result["renderSettings"].update(bloomStrength=value(bloom, "strength", 1),
                                    bloomThreshold=value(bloom, "threshold", 16))
    for identifier, fields in profile["lights"].items():
        light, = [item for item in result["lights"] if item["id"] == identifier]
        shape = light["shape"]
        if shape["receivers"]["surfaces"] or not shape["receivers"]["characters"]:
            raise ValueError(f"Expected a character-only light: {identifier}")
        light["intensity"] = value(fields, "intensity", 16)
        if "specularScale" in fields:
            shape["specularScale"] = value(fields, "specularScale", 1)
    return result


def cloth(document, fields):
    result = copy.deepcopy(document)
    material, = result["surface"]["materials"]
    props = material["extras"]["azureRenderMaterial"]
    if props["class"] != "fabric" or props["nprDiffuse"]["rimResponse"] != "view-facing":
        raise ValueError("Expected a fabric material with a view-facing rim")
    props["nprDiffuse"]["shadowScale"] = value(fields, "shadowScale", 2)
    props["specularInput"]["scale"] = value(fields, "specularScale", 1)
    return result


def glass(raw, fields):
    """Change only the material JSON. Retain all subsequent chunks verbatim."""
    if len(raw) < 20:
        raise ValueError("Incomplete GLB header")
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", raw)
    if ((magic, version, kind) != (b"glTF", 2, b"JSON") or size != len(raw)
            or length % 4 or length + 20 > size):
        raise ValueError("Invalid GLB 2 JSON chunk")
    doc = json.loads(raw[20:20 + length])
    matches = [m for m in doc.get("materials", []) if m.get("name") == fields["material"]]
    if not matches:
        return None
    for material in matches:
        params = material["extras"]["azureRenderMaterial"]["sceneRefraction"]
        params.update(distortionStrength=value(fields, "distortionStrength", 1),
                      brightness=value(fields, "brightness", 64))
    data = json.dumps(doc, separators=(",", ":"), ensure_ascii=False, allow_nan=False).encode()
    data += b" " * (-len(data) % 4)
    header = struct.pack("<4sIII4s", magic, version, size - length + len(data), len(data), kind)
    return header + data + raw[20 + length:]


def encode(document, original):
    text = json.dumps(document, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
    if b"\r\n" in original:
        text = text.replace("\n", "\r\n")
    return text.encode()


def overlay(project, profile):
    """Resolve names against the input project before creating any outputs."""
    if profile["schemaVersion"] != 1:
        raise ValueError("Unsupported atrium material profile")
    level = Path("scene/playable.azurelevel")
    source = (project / level).read_bytes()
    patches = {level: encode(lighting(json.loads(source), profile), source)}
    remaining = set(profile["cloth"])
    for path in (project / "assets/linear-display-materials").glob("*.azurematerial"):
        source = path.read_bytes()
        document = json.loads(source)
        material, = document["surface"]["materials"]
        name = material["name"]
        if name in profile["cloth"]:
            if name not in remaining:
                raise ValueError(f"Ambiguous cloth material: {name}")
            remaining.remove(name)
            patches[path.relative_to(project)] = encode(cloth(document, profile["cloth"][name]), source)
    if remaining:
        raise ValueError(f"Missing cloth materials: {sorted(remaining)}")
    matches = 0
    for path in project.glob("*/*.glb"):
        data = glass(path.read_bytes(), profile["glass"])
        if data is not None:
            matches += 1
            patches[path.relative_to(project)] = data
    if not matches or matches != profile["glass"]["meshCount"]:
        raise ValueError(f"Unexpected refraction mesh count: {matches}")
    return patches


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("output", type=Path, help="New overlay directory outside the source project")
    parser.add_argument("--profile", type=Path, default=PROFILE)
    args = parser.parse_args()
    if args.output.resolve().is_relative_to(args.project.resolve()):
        parser.error("Choose an independent output directory")
    patches = overlay(args.project, json.loads(args.profile.read_bytes()))
    args.output.mkdir()
    for relative, data in patches.items():
        target = args.output / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as stream:
            stream.write(data)
    print(f"Prepared {len(patches)} files")
