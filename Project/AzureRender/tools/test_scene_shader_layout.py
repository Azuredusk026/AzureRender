"""Check the scene ABI in one compiled program per interface variant."""

import argparse
import json
from pathlib import Path

from spirv_layout import Layout

SURFACES = {"mesh.frag", "unlit_blend_early.frag"}
CAMERAS = SURFACES | {"mesh.vert", "shadow.vert", "outline.vert", "background.frag"}
MATERIALS = SURFACES | {"shadow.frag"}
OPTIONS = {"AZURE_BINDLESS", "AZURE_REFERENCE_CAMERA", "AZURE_OBJECT_SHADOW", "AZURE_OPAQUE_RADIANCE"}


def check(binary, source, flags):
    layout = Layout(binary.read_bytes())

    def require(name, actual, expected):
        if actual != expected:
            raise AssertionError(f"{binary.name}: {name} expected {expected}, got {actual}")

    def fields(block, **expected):
        actual = layout.offsets_for(block)
        for name, offset in expected.items():
            require(f"{block}.{name}", actual.get(name), offset)

    if source in CAMERAS:
        require("camera binding", layout.bindings.get("camera"), 0)
        fields("CameraData", cameraPosition=0, clusterLighting=64, faceSdfShadowColor=176)
        if source in {"mesh.vert", "outline.vert"} and "AZURE_REFERENCE_CAMERA" in flags:
            fields("CameraData", referenceColumns=688, referenceControl=768, referenceOffset=784)
        if source == "shadow.vert":
            fields("CameraData", objectShadows=800)
        if source == "mesh.frag":
            fields("CameraData", planarEquation=800, planarFilter=864,
                   referenceControl=768 if "AZURE_OBJECT_SHADOW" in flags else None)
    if source in MATERIALS:
        fields("MaterialData", alphaCutoff=0, hairParameters=64, materialClass=112,
               materialPadding=124, nodeOpacity=140,
               opaqueRowWidth=132 if "AZURE_OPAQUE_RADIANCE" in flags else None,
               textureBase=136 if "AZURE_BINDLESS" in flags else None)
    if source in SURFACES:
        fields("CameraData", mainLightDirection=192, screenReflectionWorldToClip=448,
               nprDirectionBias=544, unlitTimeExposure=656, unlitColorGain=672)
        for binding, name in enumerate(("sceneLightData", "clusterHeaderData", "clusterIndexData"), 14):
            require(name + " binding", layout.bindings.get(name), binding)
        fields("ClusterLight", positionRadius=0, boxRows=64, boxParameters=112, characterResponse=128)
        require("ClusterLight stride", layout.strides_for("ClusterLight"), {144})


def run(catalog):
    config = json.loads(catalog.read_bytes())
    seen = set()
    for entry in config["programs"]:
        source = entry["source"]
        if source not in CAMERAS | MATERIALS:
            continue
        flags = frozenset(d.split("=")[0] for d in entry["defines"]) & OPTIONS
        if (source, flags) in seen:
            continue
        check(Path(config["binaryRoot"]) / entry["output"], source, flags)
        seen.add((source, flags))
    missing = (CAMERAS | MATERIALS) - {source for source, _ in seen}
    if missing:
        raise AssertionError(f"Missing scene shader programs: {sorted(missing)}")
    print(f"Checked {len(seen)} compiled scene shader layouts.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    run(parser.parse_args().catalog)
