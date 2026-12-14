"""Calibrate the atrium free camera from the local AZFOG001 capture.

The output is a copy of the level for an independent Player package. The
captured view and its original fog binding remain available in the input.
"""
import argparse
import copy
import json
import math
from pathlib import Path
import struct

import numpy as np


def read_volume(path):
    with path.open("rb") as stream:
        header = stream.read(20)
        if len(header) != 20:
            raise ValueError("Incomplete fog header")
        magic, width, height, depth = struct.unpack("<8s3I", header)
        size = width * height * depth * 8
        if (magic != b"AZFOG001" or not all(0 < n <= 256 for n in (width, height, depth))
                or size > 64 * 1024**2 or path.stat().st_size != size + len(header)):
            raise ValueError("Invalid AZFOG001 shape or size")
        data = np.fromfile(stream, dtype="<f2").reshape(depth, height, width, 4).astype(float)
    transmission = data[..., 3]
    if (not np.isfinite(data).all() or (data < 0).any()
            or (transmission <= 0).any() or (transmission > 1).any()):
        raise ValueError("Expected nonnegative scattering and positive transmission")
    return data


def fit_medium(fog, volume):
    """Estimate extinction from optical depth, then fit each scattering channel."""
    view = fog["captureView"]
    if fog["schemaVersion"] != 2 or view["projection"] != "perspective":
        raise ValueError("Expected a perspective capture with analytic far fog")
    projection = fog["projection"]
    width, height = projection["extent"]
    a, b, c = projection["depthEncoding"]
    depth, rows, columns, _ = volume.shape
    distances = (2 ** ((np.arange(depth) + .5) / depth / c) - b) / a
    limit = fog["analytic"]["height"]["startViewDepth"]
    even = np.arange(depth) % 2 == 0
    # Exclude the nearly transparent first metres from the log fit: the half
    # float transmission there has only a few distinct representable values.
    train = even & (distances > 3) & (distances <= limit)
    test = ~even & (distances > 0) & (distances <= limit)
    if not train.any() or not test.any():
        raise ValueError("Insufficient independent depth slices")

    y, x = np.mgrid[:rows, :columns]
    tangent = math.tan(view["fieldOfViewRadians"] / 2)
    dx = ((x + .5) * 2 / columns - 1) * tangent * width / height
    dy = ((y + .5) * 2 / rows - 1) * tangent
    lengths = distances[:, None, None] * np.sqrt(1 + dx**2 + dy**2)
    tau = -np.log(volume[train, :, :, 3])
    density = np.sum(tau * lengths[train]) / np.sum(lengths[train]**2)
    if not math.isfinite(density) or density <= 0:
        raise ValueError("No measurable extinction")
    opacity = 1 - np.exp(-density * lengths)
    weighted = volume[train, :, :, :3] * opacity[train, :, :, None]
    color = weighted.sum(axis=(0, 1, 2)) / np.sum(opacity[train]**2)
    prediction = np.empty_like(volume[test])
    prediction[..., :3] = color * opacity[test, :, :, None]
    prediction[..., 3] = 1 - opacity[test]
    error = np.abs(prediction - volume[test]).mean(axis=(0, 1, 2))
    empty = np.abs(volume[test] - [0, 0, 0, 1]).mean(axis=(0, 1, 2))
    if not np.all(error < empty):
        raise ValueError("Uniform medium failed held-out transport comparison")
    layer = dict(density=float(density), heightFalloff=0, referenceHeight=0,
                 scatteringColor=color.tolist())
    metrics = dict(trainingSlices=int(train.sum()), validationSlices=int(test.sum()),
                   emptyMediumMae=empty.tolist(), fittedMediumMae=error.tolist())
    return layer, metrics


def _follow_rig(level):
    rigs = [node["components"]["azure.third-person-camera"]["data"]
            for node in level["nodes"] if "azure.third-person-camera" in node.get("components", {})]
    if len(rigs) != 1:
        raise ValueError("Expected exactly one follow camera")
    return rigs[0]


def set_follow_rig(level, *, target_height=1.85, distance=5.35, response=5.0):
    """Configure one active boom without changing the lens, sweep radius or input."""
    rig = _follow_rig(level)
    if not (-3 <= target_height <= 10 and .01 <= response <= 100
            and max(.5, rig.get("minimumDistance", 1)) <= distance <= min(30, rig.get("maximumDistance", 8))):
        raise ValueError("Invalid follow height, distance or response")
    # A rapid deck descent must not extrapolate the swept origin below the rail.
    rig.update(targetHeight=target_height, distance=distance, response=response)


def orbit_profile(source, *, response, minimum_pitch, edge_fade):
    """Return an independent orbit profile for an existing projected-reflection level."""
    result = copy.deepcopy(source)
    rig = _follow_rig(result)
    reflection = result.get("renderSettings", {}).get("screenSpaceReflection", {})
    if not reflection.get("enabled") or reflection.get("algorithm") != "projected":
        raise ValueError("Expected an active projected reflection pass")
    if not (.01 <= response <= 100 and -85 <= minimum_pitch <= min(85, rig.get("maximumPitch", 65))
            and .001 <= edge_fade <= .5):
        raise ValueError("Invalid orbit response, pitch or reflection fade")
    rig.update(response=response, minimumPitch=minimum_pitch)
    reflection["edgeFade"] = edge_fade
    return result


def calibrate(source, volume, showcase=False):
    result = copy.deepcopy(source)
    fog = result["viewFog"]
    layer, metrics = fit_medium(fog, volume)
    fog.update(schemaVersion=3, asset="", captureView=None,
               generatedHeightVolume=dict(dimensions=[64, 36, 96], farViewDepth=64))
    fog["analytic"]["height"].update(startViewDepth=0, transmittanceBias=[0, 0, 0, 0], layers=[layer])
    if not showcase:
        # Clear a 2.72 m rail from the 1.03 m deck with the existing 0.14 m sweep.
        set_follow_rig(result)
    return result, metrics


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path, help="Input project directory")
    parser.add_argument("output", type=Path, help="New independent .azurelevel file")
    parser.add_argument("--showcase", action="store_true", help="Keep the input camera for the open route")
    args = parser.parse_args()
    source = json.loads((args.project / "scene/playable.azurelevel").read_bytes())
    volume = read_volume(args.project / "captured-fog/captured-view.azfog")
    level, metrics = calibrate(source, volume, args.showcase)
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(level, stream, ensure_ascii=False, indent=2, allow_nan=False)
        stream.write("\n")
    print(json.dumps(metrics, indent=2))
