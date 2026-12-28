"""Exercise a Unity export with the standalone Player. Run inside a dispatched GPU job."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import subprocess

import numpy as np
from PIL import Image


def read(path):
    return json.loads(path.read_bytes())


def write(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False), encoding="utf-8")


def _choice_clips(report, host=None):
    groups = report.get("runtimeAdapters", {}).get("outfits", {})
    return sum(g["count"] for g in groups.values() if g.get("parameter") and
               (host is None or g.get("node") == host))


def expected_animations(report):
    authored = {row["mesh"]: row["clips"] for row in report["bindings"]}
    return sum(authored.values()) + _choice_clips(report)


def mounted_avatar(descriptor, report, host):
    """Resolve the selected runtime graph's glTF before choosing raster vertex offsets."""
    root = (descriptor.parent / "assets").resolve(strict=True)

    def local(uri, suffix):
        if not uri.startswith("assets:/"):
            raise ValueError("Expected an exported asset reference")
        path = (root / uri.removeprefix("assets:/")).resolve()
        if not path.is_relative_to(root) or path.suffix != suffix:
            raise ValueError("Expected a model or level in the selected export")
        return read(path)

    level = local(read(descriptor)["startupScene"], ".azurelevel")
    node, = (n for n in level["nodes"] if n["id"] == host)
    item, = (r for r in level["resources"] if r["id"] == node["resourceId"])
    model = local(item["asset"], ".gltf")
    counts = {b["clips"] for b in report["bindings"] if b["node"] == host}
    if len(counts) != 1 or len(model.get("animations", [])) != counts.pop() + _choice_clips(report, host):
        raise ValueError("Mounted animation clips disagree with source and choice layers")
    return model


def selection(report, rig, model):
    # Follow the same scene, child and primitive order as GltfGeometry::visitNode.
    resource = rig["resource"]
    visible = {row["meshNode"] for row in report["bindings"]
               if row["node"] == resource and row["visible"] and row["skin"]}
    samples = []
    offset = 0

    def visit(index):
        nonlocal offset
        node = model["nodes"][index]
        if "mesh" in node:
            for primitive in model["meshes"][node["mesh"]]["primitives"]:
                count = model["accessors"][primitive["attributes"]["POSITION"]]["count"]
                if index in visible and "JOINTS_0" in primitive["attributes"]:
                    samples.append(range(offset, offset+count, max(1, count//12)))
                offset += count
        for child in node.get("children", []):
            visit(child)

    for root in model["scenes"][model.get("scene", 0)]["nodes"]:
        visit(root)
    joints = list(rig["bones"].values())
    if not samples or not joints:
        raise ValueError("Expected an active skinned surface and mapped Avatar bones")
    vertices = [row[k] for k in range(max(map(len, samples))) for row in samples if k < len(row)]
    return {"id": resource, "joints": joints, "vertices": vertices[:512-len(joints)], "morphs": True}


def movement(frames, bones):
    rotations = np.asarray([[j["localRotation"] for j in f["joints"]] for f in frames], dtype=float)
    lengths = np.linalg.norm(rotations, axis=-1, keepdims=True)
    if not np.isfinite(lengths).all() or np.any(lengths < 1e-6):
        raise ValueError("Invalid raster quaternion")
    rotations /= lengths
    # q and -q describe the same orientation.
    dots = np.abs((rotations*rotations[:1]).sum(axis=-1))
    degrees = np.degrees(2*np.arccos(np.clip(dots, 0, 1)))
    points = np.asarray([[p["world"] for p in f["vertices"]] for f in frames])
    distance = np.linalg.norm(points-points[:1], axis=-1)
    models = np.asarray([f["model"] for f in frames])
    if not np.isfinite(distance).all() or not np.allclose(models, models[:1], rtol=0, atol=1e-7):
        raise ValueError("Expected finite deformation on a stationary actor")
    if degrees.max() <= .001 or distance.max() <= 1e-5:
        raise ValueError("Expected local joint rotation and skinned vertex motion")
    changed = (degrees.max(axis=1) > .001) & (distance.max(axis=1) > 1e-5)
    if not changed.any():
        raise ValueError("No common comparison frame for bones and vertices")
    best = int(np.argmax(np.where(changed, distance.mean(axis=1), -1.)))
    names = {v: k for k, v in bones.items()}
    return {"comparisonFrame": best, "maxJointDegrees": float(degrees.max()),
            "degreesByBone": {names[j["index"]]: float(d) for j, d in zip(frames[0]["joints"], degrees.max(axis=0))},
            "animatedJoints": int((degrees.max(axis=0) > .001).sum()), "trackedVertices": distance.shape[1],
            "movingVertices": int((distance.max(axis=0) > 1e-5).sum()), "maxVertexDistance": float(distance.max()),
            "pairDegrees": float(degrees[best].max()), "pairDistance": float(distance[best].max())}


def verify(folder, report, rig, count):
    log = (folder/"player.log").read_text(encoding="utf-8", errors="replace")
    runtime = read(folder/"runtime.json")
    records = [json.loads(line) for line in (folder/"captures/azureplayer.log.jsonl").read_bytes().splitlines()]
    if (runtime["scriptErrors"] or runtime["presentationErrors"] or
            re.search(r"\b(fatal|crash|VK_ERROR_\w+)\b|VUID-|Validation Error|\[error\]", log, re.I) or
            any(str(r.get("severity", r.get("level"))).lower() in ("error", "fatal", "critical") for r in records)
            or "Allocator after unload: buffers=0 images=0" not in log):
        raise ValueError("Player validation or resource unload failed")
    expected = expected_animations(report)
    match = re.search(r"Animations:\s*(\d+)", log)
    if not match or not expected or int(match[1]) != expected:
        raise ValueError(f"Player animation count disagrees with {expected} exported clips")
    name = rig["resource"]
    poses = [json.loads(line)["nodes"][name] for line in (folder/"pose-frames.jsonl").read_bytes().splitlines()]
    route = [r for r in runtime["routeFrames"] if r["animations"]]
    images = sorted((folder/"capture").rglob("frame_*.png"))
    if any(len(items) != count for items in (images, route, poses)):
        raise ValueError(f"Expected {count} frames, got {len(images)} images, {len(route)} samples, {len(poses)} poses")
    if any((r["camera"], r["target"]) != (route[0]["camera"], route[0]["target"]) for r in route):
        raise ValueError("Camera changed during pose comparison")
    for row, pose in zip(route, poses):
        state = next(anim for anim in row["animations"] if anim["node"] == name)
        frame = pose["animation"]
        if state["clip"] != frame["clip"] or abs(state["time"]-frame["seconds"]) > 1e-6:
            raise ValueError("Runtime and raster animation samples differ")
    metrics = movement(poses, rig["bones"])
    pair = [images[0], images[metrics["comparisonFrame"]]]
    before, after = [np.asarray(Image.open(path).convert("RGB"), dtype=np.int16) for path in pair]
    difference = np.abs(before-after).max(axis=-1)
    if not difference.any():
        raise ValueError("Identical rendered images at distinct poses")
    metrics.update(animations=expected, resource=name, frames=count, animationFrames=runtime["animationFrames"],
                   changedPixels=int((difference > 0).sum()), changedGt4=int((difference > 4).sum()),
                   camera=route[0]["camera"], target=route[0]["target"],
                   samples=[r["animation"] for r in poses], pair=[p.name for p in pair],
                   screenshots={p.name: sha256(p.read_bytes()).hexdigest() for p in images})
    write(folder/"evidence.json", metrics)
    print("Animations:", expected, "moving joints:", metrics["animatedJoints"], "frames:", metrics["pair"])


def public_avatar(folder):
    from test_unity_avatar import AvatarFixture

    fixture = AvatarFixture(folder)
    first, _ = fixture.compile(name="one")
    second, _ = fixture.compile(name="two", clip_workers=2)

    def inventory(project):
        return {p.relative_to(project).as_posix(): sha256(p.read_bytes()).hexdigest()
                for p in sorted(project.rglob("*")) if p.is_file()}

    hashes = inventory(first.parent)
    if hashes != inventory(second.parent):
        raise ValueError("Repeated Avatar exports differ")
    write(folder/"exports.json", hashes)
    return first.parent/"project.azureproject"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("player", "output"):
        parser.add_argument("--"+key, type=Path, required=True)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--project", type=Path)
    source.add_argument("--fixture", action="store_true", help="Export the public Avatar twice and run it")
    parser.add_argument("--resource", help="Avatar resource ID when the scene has more than one character")
    parser.add_argument("--frames", type=int, default=12)
    parser.add_argument("--fps", type=int, default=5)
    parser.add_argument("--camera", type=float, nargs=7, help="Optional fixed pose for a second close view")
    args = parser.parse_args()
    folder, player = args.output.resolve(), args.player.resolve()
    folder.mkdir(parents=True)
    project = public_avatar(folder/"public") if args.fixture else args.project.resolve()
    report = read(project.parent/"unity-import.json")
    rig, = [r for r in report["humanoid"] if args.resource in (None, r["resource"])]
    model = mounted_avatar(project, report, rig["resource"])
    trace = folder/"pose.json"
    write(trace, {"frameLimit": args.frames, "nodes": [selection(report, rig, model)]})
    # A single focus event enables route recording without selecting any animation or state.
    write(folder/"input.json", {"schemaVersion": 1, "actions": [{"frame": 0, "action": "focus", "focused": True}]})
    command = [str(player), "--project", str(project), "--headless", "--width", "960", "--height", "540",
               "--capture-dir", str(folder/"capture"), "--capture-frames", str(args.frames),
               "--capture-fps", str(args.fps), "--fixed-frame-step", "--game-actions", str(folder/"input.json"),
               "--runtime-report", str(folder/"runtime.json"), "--save-root", str(folder/"saves")]
    if args.camera:
        command += ["--qa-camera-pose", *map(str, args.camera), "--qa-animation"]
    write(folder/"command.json", command)
    print("Player SHA256", sha256(player.read_bytes()).hexdigest(), flush=True)
    with (folder/"player.log").open("wb") as log:
        result = subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT,
                                env=dict(os.environ, AZURE_RENDER_POSE_TRACE=str(trace)))
    (folder/"exit.txt").write_text(str(result.returncode))
    result.check_returncode()
    verify(folder, report, rig, args.frames)


if __name__ == "__main__":
    main()
