"""Compare baked pose samples to the original Avatar evaluation."""

import argparse
import gzip
import json
import math
from pathlib import Path
from struct import iter_unpack

from tools.build_face_sdf import parse_glb
from tools.npr_room.humanoid_clip_export import CHANNELS, bind_source_nodes
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest


def accessor_bytes(document, binary, index, width):
    record = document["accessors"][index]
    view = document["bufferViews"][record["bufferView"]]
    start = view.get("byteOffset", 0) + record.get("byteOffset", 0)
    size = 4 * width * record["count"]
    if start < 0 or start + size > len(binary):
        raise ValueError("Animation accessor exceeds its buffer")
    return binary[start:start + size]


def accessor(document, binary, index, width):
    return list(iter_unpack("<" + "f" * width, accessor_bytes(document, binary, index, width)))


def angle(first, second):
    norm_first, norm_second = math.hypot(*first), math.hypot(*second)
    first = [value / norm_first for value in first]
    second = [value / norm_second for value in second]
    if sum(x * y for x, y in zip(first, second)) < 0:
        second = [-value for value in second]
    return math.degrees(4 * math.atan2(math.dist(first, second), math.hypot(*(x + y for x, y in zip(first, second)))))


def compare_clip(result, document, binary, mapping, motion, frames, verified_tracks):
    animation = document["animations"][motion["clipIndex"]]
    assert animation["name"] == motion["name"]
    tracks = {}
    checked_inputs = set()
    for channel in animation["channels"]:
        target = channel["target"]
        if target["path"] == "weights":
            continue
        sampler = animation["samplers"][channel["sampler"]]
        length = 4 if target["path"] == "rotation" else 3
        if sampler["input"] not in checked_inputs:
            times = accessor(document, binary, sampler["input"], 1)
            result["timeMaxSeconds"] = max(result["timeMaxSeconds"],
                *(abs(time[0] - frame["time"]) for time, frame in zip(times, frames, strict=True)))
            checked_inputs.add(sampler["input"])
        track = accessor_bytes(document, binary, sampler["output"], length)
        if len(track) != 4 * length * len(frames):
            raise ValueError("Animation transform values differ from sample count")
        tracks[target["node"], target["path"]] = track
    for node, original in mapping.items():
        base = document["nodes"][node]
        for path, field, default, axes in CHANNELS:
            track = tracks.get((node, path))
            reference = tuple(base.get(path, default))
            identity = original, field, track if track is not None else reference
            if identity in verified_tracks:
                continue
            verified_tracks.add(identity)
            measurement = {"rotation": "rotationMaxDegrees", "translation": "translationMax", "scale": "scaleMax"}
            key = measurement[path]
            compare = angle if path == "rotation" else math.dist
            values = iter_unpack("<" + "f" * len(axes), track) if track is not None else None
            for frame in frames:
                source = frame[field][original]
                expected = [source[axis] * sign for axis, sign in zip("xyzw", axes)]
                actual = next(values) if values is not None else reference
                result[key] = max(result[key], compare(actual, expected))
        result["comparedLocalTransforms"] += len(frames)


def verify(room, sample_root, rig_path, receipt_name="timer-motion-receipt.json"):
    if Path(receipt_name).name != receipt_name:
        raise ValueError("The pose receipt must be a file in the room root")
    receipt_path = room / receipt_name
    receipt = json.loads(receipt_path.read_bytes())
    if digest(rig_path) != receipt["rigSHA256"]:
        raise ValueError("The timer pose comparison requires the original rig")
    rig = json.loads(rig_path.read_bytes())["nodes"]
    root = sample_root.resolve(strict=True)
    result = {"parts": len(receipt["parts"]), "comparedLocalTransforms": 0, "rotationMaxDegrees": 0,
              "translationMax": 0, "scaleMax": 0, "timeMaxSeconds": 0, "assemblySHA256": digest(receipt_path)}
    models = []
    for part, item in receipt["parts"].items():
        model = room / "assets/heroine" / (part + ".glb")
        assert digest(model) == item["sha256"], model
        document, binary = parse_glb(model)
        models.append((document, binary, bind_source_nodes(document, rig)))

    motions = {}
    for motion in receipt["motions"].values():
        motions.setdefault(motion["name"], []).append(motion)
    seen = set()
    for batch in receipt["sampleBatches"]:
        file = (root / batch["file"]).resolve(strict=True)
        if file.parent != root or digest(file) != batch["sha256"]:
            raise ValueError(f"Timer pose sample identity differs: {batch['file']}")
        with gzip.open(file, "rt", encoding="utf-8") as stream:
            clips = json.load(stream)["clips"]
        for clip in clips:
            name = clip["name"]
            if name in seen:
                raise ValueError(f"Repeated sampled motion: {name}")
            seen.add(name)
            verified_tracks = set()
            for motion in motions.get(name, ()):
                for document, binary, mapping in models:
                    compare_clip(result, document, binary, mapping, motion, clip["frames"], verified_tracks)
            del clip
        del clips
    if not seen >= motions.keys():
        raise ValueError("Missing timer pose sample")
    result["motions"] = len(seen)
    assert result["parts"] == 7 and result["comparedLocalTransforms"] > 0
    assert result["rotationMaxDegrees"] < .1 and result["translationMax"] < .0005
    assert result["scaleMax"] < 1e-6 and result["timeMaxSeconds"] < 1e-6
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "sample-root", "rig", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--receipt", default="timer-motion-receipt.json")
    args = parser.parse_args()
    if args.output.exists():
        raise FileExistsError(args.output)
    proof = verify(args.room, args.sample_root, args.rig, args.receipt)
    write(args.output, proof)
    print(json.dumps(proof))
