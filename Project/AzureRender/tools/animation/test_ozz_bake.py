"""Exercise native track export, rejection, and legacy archive compatibility."""

import argparse
import base64
import hashlib
import json
import math
import struct
import subprocess
from pathlib import Path

from pack_ozz_skeleton import attach


LIMIT = 1e-5


def fixture(path, channel, values, scale=1, lever=None, interpolation="LINEAR"):
    width = 4 if channel == "rotation" else 3
    keyframes = struct.pack(f"<{len(values)}f", *values)
    positions = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 0, 1)
    data = struct.pack("<2f", 0, 1) + keyframes + positions
    nodes = [{"name": "animated", "scale": [scale] * 3}]
    if lever is None:
        nodes[0]["mesh"] = 0
    else:
        nodes[0]["children"] = [1]
        nodes.append({"name": "lever", "translation": [lever, 0, 0], "mesh": 0})
    graph = {
        "asset": {"version": "2.0"},
        "scenes": [{"nodes": [0]}],
        "scene": 0,
        "nodes": nodes,
        "meshes": [{"primitives": [{"attributes": {"POSITION": 2}}]}],
        "buffers": [{
            "byteLength": len(data),
            "uri": "data:application/octet-stream;base64," + base64.b64encode(data).decode(),
        }],
        "bufferViews": [
            {"buffer": 0, "byteOffset": start, "byteLength": size}
            for start, size in [(0, 8), (8, len(keyframes)), (8 + len(keyframes), 36)]
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 2, "type": "SCALAR",
             "min": [0], "max": [1]},
            {"bufferView": 1, "componentType": 5126, "count": len(values) // width,
             "type": f"VEC{width}"},
            {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC3",
             "min": [0, 0, 0], "max": [1, 0, 1]},
        ],
        "animations": [{
            "samplers": [{"input": 0, "output": 1, "interpolation": interpolation}],
            "channels": [{"sampler": 0, "target": {"node": 0, "path": channel}}],
        }],
    }
    path.write_text(json.dumps(graph), encoding="utf8")
    return path


def run(exe, *args, failure=None):
    result = subprocess.run([exe, *map(str, args)], capture_output=True, text=True, timeout=90)
    if failure is not None:
        assert result.returncode == 1 and failure in result.stderr, (args, result)
    else:
        assert result.returncode == 0, (args, result)
    return result


def metrics(result):
    return dict(word.split("=", 1) for word in result.stdout.split() if "=" in word)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def export_track(exe, source, index, output):
    result = metrics(run(exe, source, index, output))
    assert result["format"] == "azure-ozz-tracks-v1"
    assert float(result["maxMatrixError"]) <= LIMIT
    assert int(result["archiveBytes"]) == output.stat().st_size
    assert 0 < output.stat().st_size <= 64 * 1024 * 1024
    assert output.read_bytes()[1:].startswith(b"azure-ozz-tracks\0")
    verified = metrics(run(exe, "--verify-tracks", source, index, output))
    assert result == verified
    return result | {"sha256": digest(output)}


def test_fixtures(exe, out):
    small = fixture(out / "small.gltf", "translation", [.5, 0, 0] * 2, scale=.01)
    unit = fixture(out / "unit.gltf", "translation", [.5, 0, 0] * 2)
    half = fixture(out / "half.gltf", "translation", [0, 0, 0, .5, 0, 0])
    half_angle = math.radians(170) * .5
    rotations = [0, 0, 0, 1, 0, math.sin(half_angle), 0, math.cos(half_angle)]
    turn = fixture(out / "turn.gltf", "rotation", rotations, lever=2)
    far = fixture(out / "far.gltf", "rotation", rotations, lever=1000)
    step = fixture(out / "step.gltf", "translation", [0, 0, 0, 1, 0, 0], interpolation="STEP")
    zero_tangent = [0, 0, 0]
    spline = fixture(out / "spline.gltf", "translation",
                     zero_tangent + [0, 0, 0] + zero_tangent
                     + zero_tangent + [1, 0, 0] + zero_tangent, interpolation="CUBICSPLINE")

    skeleton, packed = out / "rig.ozz", out / "legacy.ozz"
    run(exe, small, "--skeleton-only", skeleton)
    legacy = metrics(run(exe, small, 0, packed))
    assert legacy["format"] == "animation" and float(legacy["maxMatrixError"]) <= LIMIT
    assert packed.read_bytes().startswith(skeleton.read_bytes())
    assert b"ozz-animation\0" in packed.read_bytes()[len(skeleton.read_bytes()):]
    prepared = out / "small-prepared.gltf"
    attach(small, prepared, skeleton.read_bytes())
    run(exe, "--verify-skeleton", small, prepared)

    results = {source.stem: export_track(exe, source, 0, out / f"{source.stem}.ozztracks")
               for source in (small, unit, half, turn)}
    turn_subdivisions = int(results["turn"]["subdivisions"])
    assert turn_subdivisions >= 32
    assert int(results["turn"]["verificationSamples"]) == 212 + 4 * turn_subdivisions
    for source in (unit, half):
        reject = out / f"reject-{source.stem}.ozz"
        run(exe, source, 0, reject, failure="Compression exceeds model-space tolerance")
        assert not reject.exists()

    for source in (step, spline):
        reject = out / f"reject-{source.stem}.ozztracks"
        run(exe, source, 0, reject, failure="Skeletal STEP and CUBICSPLINE")
        assert not reject.exists()
    reject = out / "reject-far.ozztracks"
    over_limit = run(exe, far, 0, reject, failure="Native tracks exceed model-space tolerance")
    assert not reject.exists() and float(metrics(over_limit)["maxMatrixError"]) > LIMIT
    results["farRejected"] = metrics(over_limit)

    good = out / "turn.ozztracks"
    original = good.read_bytes()
    explicit = out / "turn-explicit.ozztracks"
    explicit_result = metrics(run(exe, "--tracks", turn, 0, explicit))
    assert explicit_result | {"sha256": digest(explicit)} == results["turn"]
    assert explicit.read_bytes() == original
    unspecified = out / "without-format"
    run(exe, turn, 0, unspecified, failure="Use .ozztracks for a clip")
    assert not unspecified.exists()
    tampered = bytearray(original)
    tampered[len(tampered) // 2] ^= 1
    for name, content in [("tampered", tampered), ("truncated", original[:-1])]:
        inconsistent = out / f"{name}.ozztracks"
        inconsistent.write_bytes(content)
        run(exe, "--verify-tracks", turn, 0, inconsistent, failure="differs from the verified")
    run(exe, "--verify-tracks", small, 0, packed, failure="differs from the verified")
    run(exe, turn, 0, good, failure="Output must be a new writable file")
    assert good.read_bytes() == original
    results["legacy"] = legacy
    results["externalChecks"] = ["same-size tamper", "truncation", "legacy input", "existing output"]
    return results


def clip_count(path):
    with path.open("rb") as source:
        magic, version, _, size, chunk = struct.unpack("<4sIIII", source.read(20))
        assert (magic, version, chunk) == (b"glTF", 2, 0x4E4F534A)
        return len(json.loads(source.read(size))["animations"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--assets", type=Path, default=Path("tests/fixtures/character-codecs/assets"))
    args = parser.parse_args()
    exe, out = args.executable.resolve(), args.output.resolve()
    out.mkdir(parents=True)
    cases = test_fixtures(exe, out)
    clips, asset_hashes = [], {}
    for name in ("courier", "apprentice", "worker"):
        source = args.assets / f"{name}.glb"
        asset_hashes[name] = digest(source)
        for index in range(clip_count(source)):
            row = export_track(exe, source, index, out / f"{name}-{index}.ozztracks")
            clips.append({"asset": name, **row})
    assert len(clips) == 24
    output = {"matrixErrorLimit": LIMIT, "toolSha256": digest(exe),
              "assetSha256": asset_hashes, "fixtures": cases, "clips": clips}
    (out / "results.json").write_text(json.dumps(output, indent=2) + "\n", encoding="utf8")
    print("24 showcase clips passed export and reread, with positive and negative fixtures")


if __name__ == "__main__":
    main()
