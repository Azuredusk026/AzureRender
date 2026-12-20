"""Verify probe radiance and specular replacement in the local glass replay."""

import hashlib
import json
from pathlib import Path
import zlib

import numpy as np

from .atrium_lighting_profile import digest, read, require
from .atrium_refraction_probe import CONSTANTS, EVENTS


# Instruction locations are valid only for the authenticated pixel program.
PROGRAM = "86c625bd92af326950cf8168ebca783f58895a25aa7f564985ea34cc36748a4c"
BYTECODE = "97f06eb29147105a7cb951ba63e5369f0c312e718f504bdd8b5f52ae870d0aad"
FRAME_CONSTANTS = "c588caf1f324c256cf22285ccb1dc0317f6373219e0af467189648d550114007"
SNAPSHOT = "0afd1b6d56176437d916714fe47a14fb8580ee34e6b95b2d1f5f8065ca105795"
LUMA = np.array([.2126, .7152, .0722])


def verify_energy(diffuse, radiance, response, environment, lit, direct, transmitted,
                  weight, resolved, total):
    """Check each linear stage, independently of the final image or its grade."""
    parts = [np.asarray(x, dtype=float) for x in (
        diffuse, radiance, response, environment, lit, direct, transmitted, resolved, total)]
    require(all(x.shape == (3,) and np.isfinite(x).all() and x.min() >= -1e-6 for x in parts)
            and 0 <= weight <= 1, "Invalid linear lighting components")
    diffuse, radiance, response, environment, lit, direct, transmitted, resolved, total = parts
    comparisons = [(environment, radiance * response), (lit, diffuse + environment),
                   (resolved, direct * (1-weight) + transmitted * weight), (total, lit + resolved)]
    error = max(float(np.abs(a-b).max()) for a, b in comparisons)
    require(error < 1e-6, "Probe, diffuse or specular stages did not close")
    return dict(diffuse=float(diffuse @ LUMA), environment=float(environment @ LUMA),
                directSpecular=float(direct @ LUMA), transmission=float(transmitted @ LUMA),
                totalBeforeFog=float(total @ LUMA), weight=float(weight), maxError=error)


def decompose(steps, brightness):
    # The first probe is looped. Save all its array slices and the final accumulator.
    regs, snapshots, layers = {}, {}, []
    for step, writes in steps:
        if step == 416:
            layers.append(int(regs["r19"][2]))
        regs.update(writes)
        if step in (42, 427, 469, 2355, 2356, 2360, 2361, 2362, 2363, 2368, 2370, 2371):
            snapshots[step] = dict(regs)
    require(layers and set(layers) <= {1, 2} and 427 in snapshots and 469 not in snapshots,
            "Unexpected probe path")

    def reg(step, key, channels="xyz"):
        data = snapshots[step][key]
        return np.array([data["xyzw".index(c)] for c in channels], dtype=float)

    alpha = float(reg(42, "r10", "w")[0])
    weight = float(reg(2368, "r0", "y")[0])
    require(abs(alpha-185/255) < 1e-6 and weight == 1, "Expected full background weight")
    incident = reg(2356, "r17")
    require(np.array_equal(incident, reg(427, "r17")), "Probe radiance has changed")
    report = verify_energy(reg(2355, "r1", "xzw"), incident, reg(2360, "r3"),
                           reg(2361, "r2"), reg(2362, "r1", "xzw"), reg(2363, "r2"),
                           reg(2368, "r9", "xyw") * brightness, weight, reg(2370, "r2"),
                           reg(2371, "r1", "xzw"))
    return dict(report, layers=layers, alpha=alpha)


def verify_probe_binding(stage):
    ids = [v["descriptor"]["resource"] for v in stage["bindings"]["srv"] if v["location"]["slot"] == 3]
    require(stage["bytecode_sha256"] == BYTECODE and ids == ["ResourceId::14742"],
            "Expected the captured probe array and glass program")


def audit(source: Path, trace: Path):
    receipt = trace / "receipt.json"
    require(digest(receipt) == SNAPSHOT and digest(source / "10635PS.txt") == PROGRAM,
            "Unknown glass program or replay")
    events = read(source / "events.json")
    for event in EVENTS:
        verify_probe_binding(events[str(event)]["stages"]["PS"])
        require(digest(source / f"{event}PS1.cb") == FRAME_CONSTANTS
                and digest(source / f"{event}PS3.cb") == CONSTANTS, "Other glass constants")
    info = read(receipt)
    require(info["frame"] == 3534 and info["status"] == "passed", "Missing completed replay")
    frame = np.fromfile(source / "10635PS1.cb", "<f4").reshape(-1, 4)
    material = np.fromfile(source / "10635PS3.cb", "<f4").reshape(-1, 4)
    require(np.all(frame[29, :2] == 1) and frame[30, 2] == 1 and np.all(material[24, :3] == 1),
            "Unexpected radiance scale or transmission tint")
    rows = []
    for entry in info["fragments"]:
        point = entry["point"]
        if point["event"] != 10635:
            continue
        name = f"fragment-{len(rows):02d}.jsonz"
        require(entry["file"] == name and (trace / name).resolve().parent == trace.resolve(),
                "Unexpected sample path")
        payload = zlib.decompress((trace / name).read_bytes())
        require(hashlib.sha256(payload).hexdigest() == entry["sha256"], "Modified pixel history")
        steps = json.loads(payload)
        require(len(steps) == entry["steps"], "Incomplete pixel history")
        sample = decompose(steps, float(material[23, 2]))
        rows.append(dict(x=point["x"], y=point["y"], **sample))
    require(len(rows) == 12 and len({(r["x"], r["y"]) for r in rows}) == 12
            and all(r["environment"] > 0 for r in rows)
            and {tuple(r["layers"]) for r in rows} == {(2,), (2, 1)}, "Insufficient probe coverage")
    return dict(frame=3534, event=10635, trace=SNAPSHOT, program=PROGRAM, bytecode=BYTECODE,
                verifiedDraws=list(EVENTS), samples=rows)
