"""Verify public project structure without opening or redistributing private inputs."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def require(value, message):
    if not value:
        raise ValueError(message)


def verify(root=ROOT):
    project = read(root/"project.azureproject")
    manifest = read(root/"npr-study.json")
    scenes = manifest["scenes"]
    require(manifest["schemaVersion"] == 1 and manifest["resolution"] == [1920, 1080]
            and manifest["preload"] is True, "Study preset")
    require(len(scenes) == 3 and project["startupScene"] == scenes[0]["file"], "Three study scenes")
    require([s["animate"] for s in scenes] == [True, False, False], "Idle and frozen shots")
    require({(s["clip"], s["seconds"]) for s in scenes} == {(9, 2.5)}, "Animation contract")
    require(scenes[1]["initialTime"] == scenes[2]["initialTime"] == .7, "Reference pose")
    require(read(root/"assets/idle.json")["states"] == [{"name": "idle", "clip": 9}], "Idle state")
    reference = None
    cameras = set()
    for scene in scenes:
        require(scene["file"].startswith("assets:/"), "Local level required")
        file = (root/"assets"/scene["file"].split(":/", 1)[1]).resolve()
        require(file.parent == (root/"assets").resolve() and file.suffix == ".azurelevel", "Level path")
        doc = read(file)
        require(doc.pop("id") == file.stem, "Level identity")
        by_id = {n["id"]: n for n in doc["nodes"]}
        camera = by_id[scene["camera"]]
        cameras.add(json.dumps(camera["components"], sort_keys=True))
        doc["nodes"].remove(camera)
        subject = by_id[scene["subject"]]
        require(len(subject["materialSlots"]) == 14, "Full native bindings")
        require(subject["components"]["azure.object-shadow"]["data"]["enabled"], "Object shadow")
        settings = doc["renderSettings"]
        require(settings["pipelineId"] == "character.npr" and settings["faceSdf"] and
                settings["innerOutline"] and settings["nprLighting"]["enabled"], "NPR settings")
        require(settings["antiAliasing"] == 1 and settings["sceneLighting"], "Sampling and lighting")
        require(len(doc["lights"]) == 3 and all(light["enabled"] for light in doc["lights"]), "Lighting rig")
        if reference is None:
            reference = doc
        require(reference == doc, "Only the camera and level ID may vary across these scenes")
    require(len(cameras) == 3, "Distinct shots")
    files = read(root/"inputs.json")["files"]
    require(len(files) == len({item["target"] for item in files}) == 138, "Unique input inventory")
    require(all(len(item["sha256"]) == 64 and item["bytes"] > 0 for item in files), "Input fingerprint")
    return hashlib.sha256(json.dumps(reference, sort_keys=True).encode()).hexdigest()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--local", action="store_true")
    args = parser.parse_args()
    print("Shared scene content", verify())
    if args.local:
        from prepare import restore
        print(restore(verify_only=True), "local inputs verified")
