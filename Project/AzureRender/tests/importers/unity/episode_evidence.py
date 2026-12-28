"""Replay source-derived progression in the release Lua VM without touching player records."""
import argparse
import json
from pathlib import Path

from catalog_evidence import Catalog, HERE, execute, literal


def serial_inputs(master):
    # All services share the same indexed chapter table. In particular calendar
    # registration reads chapter IDs even for events outside their date window.
    shared = {k: master[k] for k in ("chapters", "episodes", "economy", "skins", "environments")}
    books = shared["chapters"]
    ids = {b.get("id") for b in books}
    if not all(ids) or len(ids) != len(books):
        raise ValueError("Missing or duplicate episode ID")
    plan = shared["episodes"]
    events = plan.get("calendar")
    if events:
        for entry in [*events["ordered"], events["countdown"]]:
            if not 0 < entry["index"] <= len(books) or not books[entry["index"]-1].get("rows"):
                raise ValueError("Missing scheduled episode")
    return shared


def current_signal(scene, signal):
    owners = [node for node in scene["nodes"] if node["components"].get("azure.script", {}).get("data", {}).get("enabled")]
    attached = [node for node in scene["nodes"] if "azure.screen-signal" in node["components"]]
    if len(owners) != 1 or owners != attached:
        raise ValueError("Disconnected signal must be attached to the active owner")
    node = owners[0]
    target = node["components"]["azure.screen-signal"]["data"]
    values = {**signal["parameters"], **{k: v[:3] for k, v in signal["colors"].items()}}
    expected = {k[1].lower()+k[2:]: v for k, v in values.items()}
    source = sorted(item["asset"] for item in signal["textures"].values())
    if (any(target.get(k) != v for k, v in expected.items()) or target["ratio"] != signal["stop"]
            or sorted(target[k] for k in ("flow", "ramp", "ramp2", "timeline")) != source):
        raise ValueError("Mismatched signal component")
    return dict(node=node["id"], fields=target)


def verify(data, library, published=True):
    master = data.master
    seq = master["episodes"]
    selection = set(seq["main"]) | {i for q in seq.get("series", []) for i in q["chapters"]}
    shared = serial_inputs(master)
    extra = ("special",) if seq.get("series") else ()
    runtime = data.runtime("novel", "episodes", *extra, "conversation", "direction", "scenario_effects",
                           published=published)
    for service in ("progress", "equipment"):
        runtime += data.runtime(service, published=published)
    runtime += "local master=" + literal(shared) + "\nlocal gear=" + literal(data.view["equipment"]) + "\n"
    room = data.view["novel"]["directions"]["room"]
    mounted = {}
    if published:
        from hashlib import sha256
        flow = data.load("assets:/runtime-adapters.azluadata")["sceneFlow"]
        target = data.load(flow["levels"][-1]["asset"])
        mounted = current_signal(data.scene, room["signal"])
        if current_signal(target, room["signal"]) != mounted:
            raise ValueError("Mismatched signal between startup paths")
        maps = room["signal"]["textures"]
        for binding in maps.values():
            asset = data.asset(binding["asset"])
            digest = data.hashes[binding["asset"]] = sha256(asset.read_bytes()).hexdigest()
            if digest != binding["sha256"]:
                raise ValueError("Mismatched connection signal map")
    runtime += "local room=" + literal(room) + "\n"
    result = execute(library, runtime + (HERE / "replay_episodes.lua").read_text("utf8"))
    if (result["special"] != len(selection) - len(seq["main"])
            or result["finished"] != len(seq["main"]) or result["outfits"] != len(seq["layout"]["choices"])
            or result["skipped"] != len(seq["main"])*(len(seq["main"])-1)//2):
        raise ValueError("Incomplete serial progression coverage")
    return dict(host="Lua/service", verifiedPublishedScripts=published, results=result, hashes=data.hashes,
                signal=room["signal"], mounted=mounted, chapterInputs=len(shared["chapters"]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(Catalog(args.project), args.lua), indent=2))
