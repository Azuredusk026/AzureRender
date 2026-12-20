"""Audit the native projected reflection weight and its radiance before fog."""

import argparse
import copy
import hashlib
import io
import json
from pathlib import Path
import zipfile
import zlib

import numpy as np

from .atrium_lighting_profile import digest, read, require
from .atrium_reflection_probe import pack_truncated, unpack_hdr
from .atrium_refraction_energy import LUMA, SNAPSHOT
from .atrium_sign_probe import _json


ARCHIVE = "43788d985d4ad27c54c9e5142fe6eb7cca7130339dc2a3dc5a9d3ca65b65c811"
CONSUMER = "052cf218faf38ad6b5a9004a563936ec3e2826778c6fc2662852f941a323f80d"
STAGES = "b5b7674cf375a4b07da4e1b4b77b20605c8d07b484cdb9cbb20e4f9993529d9a"


def texture(container, entry, name, resource, dtype):
    """The archive is in render-target scan order, bounds are display coordinates."""
    x, y, end_x, end_y = entry["bounds"]
    raw = container[name+"_packed"]
    require(raw.dtype == np.uint8 and entry["resource"] == f"ResourceId::{resource}"
            and hashlib.sha256(raw.tobytes()).hexdigest() == entry["sha256"],
            "Changed reflection crop or binding")
    return raw.view(dtype).reshape(end_y-y, end_x-x)[::-1]


def bilinear(grid, origin, point):
    uv = (np.asarray(point, float)+.5)/2-.5-np.asarray(origin, float)
    require(uv.shape == (2,) and np.isfinite(uv).all() and (uv >= 0).all()
            and np.all(uv < np.array(grid.shape[:2][::-1])-1), "Incomplete reflection footprint")
    x, y = uv.astype(int)
    dx, dy = uv - (x, y)
    top = (1-dx)*grid[y, x]+dx*grid[y, x+1]
    bottom = (1-dx)*grid[y+1, x]+dx*grid[y+1, x+1]
    return top*(1-dy)+bottom*dy


def history(item, folder):
    name = f"fragment-{item['index']:02d}.jsonz"
    require(item["file"] == name and (folder / name).resolve().parent == folder.resolve(),
            "Unknown fragment path")
    payload = zlib.decompress((folder / name).read_bytes())
    require(hashlib.sha256(payload).hexdigest() == item["sha256"], "Changed fragment")
    regs, steps = {}, {}
    for op, values in json.loads(payload):
        regs.update(values)
        if op in (2192, 2194, 2195, 2198, 2207, 2209):
            steps[op] = dict(regs)
    return steps


def verify_mix(probe, screen, alpha, actual):
    require(0 <= alpha <= 1, "Invalid screen weight")
    terms = np.array([probe, screen, actual], dtype=float)
    require(terms.shape == (3, 3) and np.isfinite(terms).all() and terms.min() >= 0,
            "Invalid reflection input")
    error = float(np.max(np.abs(terms[0]*(1-alpha)+terms[1]*alpha-terms[2])))
    require(error < 1e-6, "Incorrect probe and screen blend")
    return error


def audit(archive, shader, fragments, stages, bounds):
    require(digest(archive) == ARCHIVE and digest(shader) == CONSUMER
            and digest(fragments/"receipt.json") == SNAPSHOT
            and digest(stages/"receipt.json") == STAGES, "Different reflection capture")
    with zipfile.ZipFile(archive) as source:
        meta = json.loads(source.read("native-sampling.json"))
        records = meta["records"]
        require(meta["frame"] == 3534 and records["confidence"]["event"] == 8912
                and records["filtered"]["bounds"] == records["confidence"]["bounds"],
                "Other native frame")
        with np.load(io.BytesIO(source.read("native-stage-values.npz")), allow_pickle=False) as planes:
            confidence = texture(planes, records["confidence"], "confidence", 15777, "u1")/255.
            color = unpack_hdr(texture(planes, records["filtered"], "filtered", 15925, "<u4"))
            target = texture(planes, records["consumerHdr"], "consumerHdr", 15858, "<u4")
    desc = read(stages/"receipt.json")["targets"]
    images = {}
    for event in (8911, 8912, 8927, 8944, 8969):
        record = desc[str(max(8912, event))][str(event)]
        path = stages/f"{event}-target.raw"
        require(record["resource"] == "ResourceId::15858" and digest(path) == record["sha256"],
                "Changed scene attachment")
        images[event] = np.fromfile(path, "<u4").reshape(1440, 2560)[::-1]
    x, y, u, v = records["consumerHdr"]["bounds"]
    require(np.array_equal(images[8912][y:v, x:u], target), "Separate replays disagree")
    x, y, u, v = read(bounds)["reflect"]
    region = np.s_[y:v, x:u]
    counts = {str(j): int(np.count_nonzero(images[i][region] != images[j][region]))
              for i, j in ((8911, 8912), (8912, 8927), (8927, 8944), (8944, 8969))}
    require(counts == {"8912": 325632, "8927": 0, "8944": 0, "8969": 0}, "Unexpected write region")
    samples, mismatches = [], []
    origin = records["filtered"]["bounds"][:2]
    for item in read(fragments/"receipt.json")["fragments"]:
        p = item["point"]
        if p["event"] != 8912:
            continue
        point = p["x"], p["y"]
        written = pack_truncated(np.asarray(item["output"][:3], "<f2"))
        if images[8912][point[1], point[0]] != written:
            mismatches.append(dict(index=item["index"], surface=p["surface"]))
            continue
        if p["surface"] != 17:
            continue
        steps = history(item, fragments)
        probe = steps[2192]["r4"][:3]
        alpha = float(steps[2194]["r0"][2])
        screen = steps[2195]["r3"][:3]
        actual = steps[2198]["r4"][:3]
        error = verify_mix(probe, screen, alpha, actual)
        color_error = float(np.max(np.abs(bilinear(color, origin, point)-screen)))
        weight_error = abs(float(bilinear(confidence, origin, point))-alpha)
        require(color_error <= 5e-4 and weight_error <= 1e-5, "Bilinear sample mismatch")
        samples.append(dict(x=point[0], y=point[1], alpha=alpha, probe=float(probe@LUMA),
                            screen=float(screen@LUMA), reflected=float(steps[2207]["r4"][:3]@LUMA),
                            beforeFog=float(steps[2209]["r1"][:3]@LUMA), mixError=error,
                            screenError=color_error, weightError=weight_error))
    require(len(samples) == 5 and min(v["alpha"] for v in samples) > .99, "Missing floor evidence")
    return dict(frame=3534, event=8912, crop=records["confidence"]["bounds"],
                texels=confidence.size, aboveHalf=int(np.sum(confidence > .5)),
                full=int(np.sum(confidence == 1.)), median=float(np.median(confidence)),
                archive=ARCHIVE, trace=SNAPSHOT, program=CONSUMER, stages=STAGES,
                bounds=[x, y, u, v], writes=counts, samples=samples, rejected=mismatches)


def set_weight(scene, weight):
    """Change only the eligibility multiplier. No target samples enter the project."""
    updated = copy.deepcopy(scene)
    profile = updated["renderSettings"]["screenSpaceReflection"]
    require(profile.get("algorithm") == "projected" and profile["enabled"] is True
            and profile["strength"] == .5 and weight in (0., 1.), "Unexpected projected reflection settings")
    profile["strength"] = float(weight)
    return updated


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("archive", "shader", "fragments", "stages", "bounds", "result"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    proof = audit(args.archive, args.shader, args.fragments, args.stages, args.bounds)
    with args.result.open("xb") as stream:
        stream.write(_json(proof))
