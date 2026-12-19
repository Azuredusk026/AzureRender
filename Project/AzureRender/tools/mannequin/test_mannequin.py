"""Check imported UE skinning, sample references, and deterministic player replays."""
import argparse
from hashlib import sha256
import json
import math
from pathlib import Path

import numpy as np

from bake import CLIPS, Source, contract
from samples import SAMPLES, WORKSHOP, MOUNT


def require(condition, message):
    if not condition:
        raise ValueError(message)


def metadata(path):
    return json.loads(path.read_bytes())


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def check_model(path, guide=False):
    model = Source(path.read_bytes())
    doc = model.g
    require("Epic Games" in doc["asset"]["copyright"], "Missing provenance")
    require(contract(doc["nodes"]) == metadata(WORKSHOP / "rig.json"), "Joint mapping")
    skin, = doc["skins"]
    require(len(set(skin["joints"])) == 89, "Expected 89 Manny joints")
    require(model.inverse_bind().shape == (89, 4, 4), "Inverse bind count")
    mesh, = doc["meshes"]
    require(len(mesh["primitives"]) == 2 and len(doc["materials"]) == 2, "Material slots")
    require(len(doc["images"]) == 4, "Both slots require color and ORM textures")
    count = 0
    for part in mesh["primitives"]:
        attrs = {key: model.array(index) for key, index in part["attributes"].items()}
        count += len(attrs["POSITION"])
        weights = attrs["WEIGHTS_0"]
        require(weights.shape[1] == 4 and np.all(weights >= 0), "Invalid weights")
        require(np.allclose(weights.sum(1), 1, atol=1e-6), "Unnormalized weights")
        require(attrs["JOINTS_0"].max() < 89, "Unknown joint")
        require(model.array(part["indices"]).max() < len(weights), "Invalid triangle")
    require(count == 48705, f"Unexpected LOD: {count} vertices")
    names = CLIPS[:1] if guide else (*CLIPS, "TurnLeft", "TurnRight")
    require(tuple(c["name"] for c in doc["animations"]) == names, "Clip order")
    for i, clip in enumerate(doc["animations"]):
        driven = set()
        for channel in clip["channels"]:
            node, field = channel["target"]["node"], channel["target"]["path"]
            driven.add((node, field))
            sampler = clip["samplers"][channel["sampler"]]
            times, values = (model.array(sampler[k]) for k in ("input", "output"))
            require(len(times) == len(values) and np.all(np.diff(times[:, 0]) > 0), "Clip time")
            require(np.isfinite(values).all(), "Non-finite key")
            if field == "rotation":
                require(np.allclose(np.linalg.norm(values, axis=1), 1, atol=1e-5), "Quaternion")
            if i in (1, 2, 6, 7):
                require(np.allclose(values[0], values[-1], atol=1e-5), "Gait loop")
        require(len(driven) == 89 * 3, "Incomplete animation channels")
    return digest(path)


def check_assets():
    main = check_model(WORKSHOP / "assets/manny.glb")
    guide = check_model(SAMPLES["Exploration"] / MOUNT / "manny-guide.glb", True)
    for label, folder in [*SAMPLES.items(), ("Workshop", WORKSHOP)]:
        doc = metadata(folder / "project.azureproject")
        entry, = doc["mounts"]
        if label in SAMPLES:
            require(entry == {"name": "assets", "path": MOUNT}, label + " must require its import")
        assets = folder / entry.get("localPath", entry["path"])
        for name in ("hero.gltf", "guide.gltf", "apprentice.glb", "courier.glb", "worker.glb"):
            require(not any(assets.rglob(name)), label + " unexpected reference model: " + name)
        require(digest(assets / "manny.glb") == main, label + " model")
        require(metadata(assets / "manny.json") == metadata(WORKSHOP / "assets/manny.json"),
                label + " graph")
        if label in ("Exploration", "Courtyard"):
            require(digest(assets / "manny-guide.glb") == guide, label + " guide")
        for ext in ("*.azurelevel", "*.azureprefab"):
            for path in assets.rglob(ext):
                scene = metadata(path)
                refs = {r["id"]: r.get("asset") for r in scene.get("resources", [])}
                for ref in refs.values():
                    if ref and ref.startswith("assets:/"):
                        require((assets / ref.removeprefix("assets:/")).is_file(), f"{path}: {ref}")
                for actor in scene["nodes"]:
                    parts = actor.get("components", {})
                    if "azure.animator" not in parts:
                        continue
                    player = "azure.character" in parts
                    expected = "assets:/manny.glb" if player else "assets:/manny-guide.glb"
                    require(refs[actor["resourceId"]] == expected, str(path))
                    if player:
                        require(parts["azure.animator"]["data"]["asset"] == "assets:/manny.json", str(path))
                        require(parts["azure.character"]["data"]["inertialMovement"], str(path))
    print("Manny", main, "guide", guide)


def check_replay(path, route):
    data = metadata(path)
    frames = data["routeFrames"]
    expected = {"course": 766, "loading-bay": 490}[route]
    require(len(frames) == expected and data["animationFrames"] == expected, "Replay duration")
    require(not data["presentationErrors"] and not data["scriptErrors"], "Player errors")
    require(data["replayedActions"] == len(metadata(WORKSHOP / "replay" / (route + ".json"))["actions"]),
            "Missing input")
    actors = [next(a for a in f["characters"] if a["node"] == "manny") for f in frames]
    states = sorted({c["state"] for c in actors})
    clips = sorted({sample["clip"] for f in frames for a in f["animations"] if a["node"] == "manny"
                    for sample in a["samples"] if sample["weight"] > .01})
    require(all(math.isfinite(p) for c in actors for p in c["position"]), "Invalid position")
    require({"gait", "stride", "jump-start", "jump-air", "jump-land", "turn-left"} <= set(states),
            "Missing locomotion state")
    require(clips == list(range(8 if route == "loading-bay" else 7)), "Unexpected sample coverage")
    require(max(c["position"][1] for c in actors) > .8 and actors[-1]["grounded"], "Missing landing")
    result = dict(route=route, frames=expected, states=states, clips=clips,
                  inputSha256=digest(WORKSHOP / "replay" / (route + ".json")),
                  reportSha256=digest(path))
    if route == "loading-bay":
        require("turn-right" in states, "Missing right turn")

        def box_position(index):
            body = next(b for b in frames[index]["dynamicBodies"] if b["node"] == "box-a")
            return [body["position"][axis] for axis in (0, 2)]

        distance = math.dist(box_position(0), box_position(-1))
        require(distance > 2, "Missing push")
        result["horizontalBoxTravelMeters"] = round(distance, 4)
    print(json.dumps(result, ensure_ascii=False))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reports", type=Path, help="Directory containing course.json and loading-bay.json")
    args = parser.parse_args()
    check_assets()
    if args.reports:
        for route in ("course", "loading-bay"):
            check_replay(args.reports / (route + ".json"), route)
