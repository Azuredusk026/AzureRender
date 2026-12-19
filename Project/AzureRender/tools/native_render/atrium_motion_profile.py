"""Derive and apply the local Atrium motion profile without editing source clips."""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
from pathlib import Path

import numpy as np

from tools.retarget_animation import qmatrix, read_glb


SOURCE_GRAPH = "083c7fe1b76076b17e3bfe6137600ef6bc7bd31b01c0250bc70f43ec112d314b"
SOURCE_MODEL = "fc5a018801b583d1a7a3397ab9c866b7d49dcdbb35e027cb46f58dbf0f1babd0"


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def configure(source):
    graph = copy.deepcopy(source)
    motion = graph["locomotion"]
    foot = graph["footPlant"]
    if (graph["schemaVersion"] != 2 or motion["schemaVersion"] != 1 or
            [s["clip"] for s in motion["samples"]] != [9, 7, 8] or
            [s["clip"] for s in foot["contacts"]] != [7, 8, 9] or
            len(foot["legs"]) != 2):
        raise ValueError("Motion profile requires the verified three-way contact graph")
    motion.update(maximumCyclesPerSecond=1.55, smoothingSeconds=.12)
    _, walk, run = motion["samples"]
    walk.update(strideLength=1.64)
    run.update(speed=3.6, strideLength=3.42)
    foot.update(maximumCorrection=.105, bendLimits={
        "minimumDegrees": 4.5, "maximumCorrectionDegrees": 21,
        "correctionDegreesPerSecond": 405, "anticipationSeconds": .045,
    }, acquire=.63, release=.4, releaseSeconds=.08)
    walk, run, _ = foot["contacts"]
    walk.update(left=[.785, .20], right=[.285, .70], overreachReleaseSeconds=.08)
    run.update(left=[.895, .10], right=[.395, .60])
    return graph


def contact_fixture(scene):
    """Keep collision, camera and lights while submitting only the skinned actor."""
    data = copy.deepcopy(scene)
    nodes = {n["id"]: n for n in data["nodes"]}
    keep = {"camera", "hero"} | {light["nodeId"] for light in data["lights"]}
    keep.update(n["id"] for n in data["nodes"] if "azure.rigid-body" in n["components"])
    for key in list(keep):
        path = set()
        while nodes[key].get("parentId"):
            if key in path:
                raise ValueError("Cyclic fixture hierarchy")
            path.add(key)
            key = nodes[key]["parentId"]
            keep.add(key)
    data["nodes"] = [n for n in data["nodes"] if n["id"] in keep]
    for item in data["nodes"]:
        if item["id"] == "hero":
            continue
        item["resourceId"] = ""
        item.pop("materialSlots", None)
        components = item["components"]
        components.pop("azure.animator", None)
        if "azure.renderable" in components:
            components["azure.renderable"]["data"]["visible"] = False
    data["resources"] = [row for row in data["resources"] if row["id"] == "hero"]
    if len(data["resources"]) != 1:
        raise ValueError("Expected a single actor resource")
    data.pop("sceneImports", None)
    data["renderSettings"]["screenSpaceReflection"]["enabled"] = False
    return data


def trace_config():
    return {"frameLimit": 780, "nodes": [{"id": "hero", "joints": [
        296, 295, 285, 282, 279, 278, 277, 274, 271, 270], "morphs": True}]}


def _save(output, document):
    with output.open("x", encoding="utf-8", newline="\r\n") as stream:
        json.dump(document, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")


def _curve(doc, binary, index):
    ac = doc["accessors"][index]
    view = doc["bufferViews"][ac["bufferView"]]
    width = {"VEC4": 4, "VEC3": 3, "SCALAR": 1}[ac["type"]]
    if (ac["componentType"] != 5126 or "sparse" in ac or view["buffer"] != 0 or
            view.get("byteStride", 4 * width) != 4 * width):
        raise ValueError("Expected contiguous float tracks")
    return np.frombuffer(binary, dtype="<f4", count=width * ac["count"],
                         offset=view.get("byteOffset", 0) + ac.get("byteOffset", 0)
                         ).reshape(-1, width).astype(float)


def _sample(track, t, rotation):
    times, samples = track
    index = np.searchsorted(times, t)
    if index == 0 or index == len(times):
        return samples[0 if not index else -1]
    a, b = samples[index - 1:index + 1]
    if rotation and a @ b < 0:
        b = -b
    fraction = (t - times[index - 1]) / (times[index] - times[index - 1])
    return a + fraction * (b - a)


def measure(path, graph):
    """Sample both feet in model space. These are local, in-place clips."""
    doc, chunks = read_glb(path)
    binary = chunks[1][1]
    nodes = doc["nodes"]
    parent = {child: i for i, node in enumerate(nodes) for child in node.get("children", [])}
    result = {}
    for sample in graph["locomotion"]["samples"][1:]:
        index = sample["clip"]
        duration = sample["duration"]
        clip = doc["animations"][index]
        contacts, = [c for c in graph["footPlant"]["contacts"] if c["clip"] == index]
        tracks = {}
        for channel in clip["channels"]:
            sampler = clip["samplers"][channel["sampler"]]
            if sampler.get("interpolation", "LINEAR") != "LINEAR":
                raise ValueError("Unexpected interpolation in gait loop")
            target = channel["target"]
            tracks[target["node"], target["path"]] = (
                _curve(doc, binary, sampler["input"]).ravel(),
                _curve(doc, binary, sampler["output"]))
        sides = {}
        for leg, side in zip(graph["footPlant"]["legs"], ("left", "right"), strict=True):
            ankle, = [i for i, n in enumerate(nodes) if n.get("name") == leg["joints"][2]]
            chain = [ankle]
            while chain[-1] in parent:
                p = parent[chain[-1]]
                if p in chain:
                    raise ValueError("Cyclic skeleton")
                chain.append(p)
            phases = np.arange(round(duration * 60)) / round(duration * 60)
            positions = []
            for phase in phases:
                point = np.asarray(leg["sole"])
                for joint in chain:
                    def value(prop, default):
                        key = (joint, prop)
                        if key in tracks:
                            return _sample(tracks[key], phase * duration, prop == "rotation")
                        return np.asarray(nodes[joint].get(prop, default))
                    point = (qmatrix(value("rotation", [0, 0, 0, 1])) @
                             (point * value("scale", [1, 1, 1])) + value("translation", [0, 0, 0]))
                positions.append(point)
            trace = np.asarray(positions)
            velocity = (np.roll(trace[:, 2], 1) - np.roll(trace[:, 2], -1)) * len(trace) / (2 * duration)
            start, end = contacts[side]
            active = ((phases - start) % 1) < ((end - start) % 1)
            sides[side] = {"samples": int(active.sum()),
                           "medianStanceSpeed": float(np.median(velocity[active])),
                           "medianHeightMm": float(1000 * np.median(trace[active, 1])),
                           "strideAtSourceRate": float(np.median(velocity[active]) * duration)}
        result[str(index)] = {"seconds": duration, "configuredStride": sample["strideLength"],
                              "clip": clip["name"], "sides": sides}
    return result


def prepare(graph, model, output):
    if sha(graph) != SOURCE_GRAPH or sha(model) != SOURCE_MODEL:
        raise ValueError("Unexpected input digest. Keep original sources intact.")
    candidate = configure(json.loads(graph.read_bytes()))
    measurement = measure(model, candidate)
    _save(output, candidate)
    return {"sourceGraph": SOURCE_GRAPH, "model": SOURCE_MODEL,
            "output": sha(output), "measurement": measurement}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("graph", type=Path)
    parser.add_argument("model", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--trace", type=Path)
    parser.add_argument("--fixture", nargs=2, type=Path, metavar=("LEVEL", "OUTPUT"))
    options = parser.parse_args()
    record = prepare(options.graph, options.model, options.output)
    if options.trace:
        _save(options.trace, trace_config())
        record["trace"] = sha(options.trace)
    if options.fixture:
        source, target = options.fixture
        _save(target, contact_fixture(json.loads(source.read_bytes())))
        record.update(sourceLevel=sha(source), fixture=sha(target))
    print(json.dumps(record, indent=2, allow_nan=False))
