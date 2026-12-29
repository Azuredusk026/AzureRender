"""Author two looping poses from the project's local UE5 landing take."""
from __future__ import annotations

from copy import deepcopy
from pathlib import Path

import numpy as np

from binary_gltf import accessor, encode, load, samples


def multiply(a, b):
    v = a[3] * b[:3] + b[3] * a[:3] + np.cross(a[:3], b[:3])
    return np.append(v, a[3] * b[3] - a[:3] @ b[:3])


def turn(q, parent, angle):
    # Convert a world-space bank into the arm's animated local space.
    world = np.array([0., 0., np.sin(angle * .5), np.cos(angle * .5)])
    local = multiply(parent * [-1, -1, -1, 1], multiply(world, parent))
    return multiply(local, q)


def cycle(doc, data, source, glide):
    clip = deepcopy(source)
    clip["name"] = "CrestBalance" if glide else "Gather"
    t = np.linspace(0., 1., 33)
    timing = accessor(doc, data, (t * (1.36 if glide else 1.65)).astype("<f4")[:, None], True)
    phase = t * (2 * np.pi)
    # Both feet remain on the ground throughout this part of the take.
    sample_time = (.083 + .011 * np.sin(2 * phase) + .007 * np.sin(phase) if glide
                   else .038 + .006 * np.cos(phase))
    parents = {c: i for i, n in enumerate(doc["nodes"]) for c in n.get("children", [])}
    rotations = {}
    channels = {}
    for channel in clip["channels"]:
        track = clip["samplers"][channel["sampler"]]
        target = channel["target"]
        index = target["node"]
        knots = samples(doc, data, track["input"]).ravel()
        values = samples(doc, data, track["output"])
        frames = np.stack([np.interp(sample_time, knots, v) for v in values.T], axis=1)
        if target["path"] == "rotation":
            frames /= np.linalg.norm(frames, axis=1, keepdims=True)
            rotations[index] = frames
        channels[channel["sampler"]] = frames

    for k, a in enumerate(phase):
        world = {}
        for index, q in sorted(rotations.items()):
            parent = world.get(parents.get(index), np.array([0., 0., 0., 1.]))
            name = doc["nodes"][index]["name"]
            if glide and name in ("upperarm_l", "upperarm_r"):
                lean = .12 * np.sin(a) + .05 * np.cos(2 * a)
                q[k] = turn(q[k], parent, (.88 if name.endswith("_l") else -.76) + lean)
            if glide and name == "spine_02":
                q[k] = turn(q[k], parent, .09 * np.sin(a + 1.))
            world[index] = multiply(parent, q[k])
    for sampler, frames in channels.items():
        clip["samplers"][sampler].update(input=timing, output=accessor(doc, data, frames.astype("<f4")))
    return clip


def character(path: Path) -> bytes:
    doc, data = load(path)
    takes = doc["animations"]
    if len(takes) != 8 or takes[5]["name"] != "MM_Land":
        raise ValueError("Expected the eight Core3CShowcase takes with MM_Land at index 5")
    for glide in (True, False):
        takes.append(cycle(doc, data, takes[5], glide))
    return encode(doc, data)


def graph(doc: dict) -> dict:
    doc["parameters"].extend([dict(name="sliding", type="bool", default=False),
                              dict(name="charge", type="float", default=0.)])
    doc["states"] = [s for s in doc["states"] if not s["name"].startswith("turn-")]
    doc["states"].extend([dict(name="glide", clip=8, loop=True), dict(name="brace", clip=9, loop=True)])
    for clip in (8, 9):
        doc["footPlant"]["contacts"].append(dict(clip=clip, left=[0, 1], right=[0, 1]))
    doc["footPlant"]["alignSlope"] = True
    doc["footPlant"]["pelvis"] = dict(path="root/pelvis", maximumDrop=.105, responseSeconds=.055)
    doc["footPlant"]["probeDistance"] = .4
    doc["footPlant"]["soleFootprint"]["swingClearance"]["maximumGrade"] = .81
    edges = []
    def edge(origin, dest, key, op, value, duration):
        edges.append({"from": origin, "to": dest, "blendSeconds": duration,
                      "conditions": [{"parameter": key, "op": op, "value": value}]})
    for origin in ("glide", "brace"):
        edge(origin, "jump-start", "phase", "==", 1, .07)
        edge(origin, "jump-air", "grounded", "==", False, .095)
    for origin in ("gait", "stride", "jump-land", "glide"):
        edge(origin, "brace", "charge", ">", .01, .18)
    for origin in ("gait", "stride", "jump-land", "brace"):
        edge(origin, "glide", "sliding", "==", True, .18)
    edge("glide", "stride", "sliding", "==", False, .21)
    edge("brace", "gait", "charge", "<", .01, .18)
    edges.extend(e for e in doc["transitions"] if not e["from"].startswith("turn-"))
    doc["transitions"] = edges
    return doc
