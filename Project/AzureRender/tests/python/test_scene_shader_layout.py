"""Check the scene ABI in one compiled program per interface variant."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
from itertools import product
import json
from pathlib import Path

from render_capture_layout import CAMERA_UNIFORM_BYTES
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
            fields("CameraData", objectShadows=CAMERA_UNIFORM_BYTES)
            require("Shadow raster stride", layout.strides_for("ReferenceObjectShadowRaster"), {128})
        if source == "mesh.frag":
            fields("CameraData", planarEquation=800, planarFilter=CAMERA_UNIFORM_BYTES - 16,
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


def check_transparency(directory):
    # Both raw blend paths use mesh vertices without the optional object-shadow varying.
    fragments = {}
    for name, suffix in product(("unlit_blend_early", "character_projected_history"), ("", "_bindless")):
        path = directory / f"{name}{suffix}.frag.spv"
        fragments[path.name] = Layout(path.read_bytes()).inputs
    projections = ("", "_projected", "_projected_bindless")
    for projection, skin, camera in product(projections, ("", "_compute"), ("", "_reference_camera")):
        path = directory / f"mesh{projection}{skin}{camera}.vert.spv"
        outputs = Layout(path.read_bytes()).outputs
        for name, inputs in fragments.items():
            if not outputs or outputs != inputs:
                diff = outputs.items() ^ inputs.items()
                raise AssertionError(f"{path.name} -> {name}: varying mismatch {diff}")


def run(catalog):
    config = json.loads(catalog.read_bytes())
    directory = Path(config["binaryRoot"])
    check_transparency(directory)
    seen = set()
    for entry in config["programs"]:
        source = entry["source"]
        if source not in CAMERAS | MATERIALS:
            continue
        flags = frozenset(d.split("=")[0] for d in entry["defines"]) & OPTIONS
        if (source, flags) in seen:
            continue
        check(directory / entry["output"], source, flags)
        seen.add((source, flags))
    missing = (CAMERAS | MATERIALS) - {source for source, _ in seen}
    if missing:
        raise AssertionError(f"Missing scene shader programs: {sorted(missing)}")
    print(f"Checked {len(seen)} compiled scene shader layouts.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    run(parser.parse_args().catalog)
