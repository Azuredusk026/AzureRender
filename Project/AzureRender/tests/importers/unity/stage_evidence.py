"""Verify published stage cues against the package, without using a game save or GPU."""
from __future__ import annotations

import argparse
import json
from collections import Counter
from pathlib import Path

from catalog_evidence import Catalog, HERE, execute, literal


def select_programs(master):
    actions = {"SetDirectionDelaySeconds", "CameraStop_1", "PlaySE", "VoiceDefectRatio"}
    programs, counts = [], Counter()
    for chapter in master["chapters"]:
        rows = [r for r in chapter["rows"] if r["op"] in actions or r["op"].startswith(("Direction", "ScreenSharing_"))]
        if rows:
            counts.update(r["op"] for r in rows)
            programs.append(dict(name=chapter["id"], rows=rows))
    return programs, counts


def replay(runtime, master, library, native, projection):
    programs, counts = select_programs(master)
    sounds = {**master["sounds"], **{e["key"]: e["asset"] for e in master["system"]}}
    source = runtime
    for key, value in (("config", dict(screenEffects=native, directions=dict(projection=projection))),
                       ("stories", programs), ("sounds", sounds)):
        source += "local " + key + "=" + literal(value) + "\n"
    result = execute(library, source + (HERE / "replay_stage.lua").read_text("utf8"))
    if (result["programs"] != len(programs) or result["interrupted"] != sum(counts.values())
            or result["restored"] != result["interrupted"]):
        raise ValueError("Did not exercise every stage command")
    return dict(result, counts=counts)


def emissions(data, library, runtime, nodes):
    equipment = data.view["equipment"]
    props = [p for p in equipment.get("props", {}).values() if p.get("pulses")]
    if not props:
        return {}
    resources = {x["id"]: x["asset"] for x in data.scene["resources"] if "asset" in x}
    levels = {n["id"]: n for n in data.scene["nodes"]}
    events = {p["scenario"] for p in props}
    lines = {str(r["line"]): r for b in data.master["chapters"] if b["type"] in events for r in b["rows"]}
    targets, cues = set(), 0
    for prop in props:
        for cue in prop["pulses"]:
            r = lines[str(cue["line"])]
            spans = [cue[k] for k in ("delay", "rise", "hold", "fall")]
            if r["op"] != cue["command"] or list(map(float, r["args"])) != spans:
                raise ValueError("Emission cue drift")
            cues += 1
        for target in prop["targets"].values():
            node, slot = target["node"], target["slot"]
            control = nodes[target["controller"]]["azure.material-emission"]["data"]
            if control != dict(slot=slot, targetNode=node, gain=0) or (node, slot) in targets:
                raise ValueError("Invalid emission controller")
            targets.add((node, slot))
            renderer = levels[node]
            if renderer["materialSlots"][slot] != target["source"]:
                raise ValueError("Replaced emission source")
            model = data.load(resources[renderer["resourceId"]])
            raw, = [m for m in model["materials"] if m.get("extras", {}).get("azureSlotId") == slot]
            uri = "assets:/material-" + target["source"] + ".azurematerial"
            bound, = data.load(uri)["surface"]["materials"]
            for surface in (raw, bound):
                strength = surface.get("extensions", {}).get("KHR_materials_emissive_strength", {})
                if ([v * strength.get("emissiveStrength", 1) for v in surface["emissiveFactor"]] != target["rgb"]
                        or surface.get("alphaMode") != bound.get("alphaMode")):
                    raise ValueError("Emission or transparency changed")
    code = runtime + data.runtime("actor") + data.runtime("equipment")
    for name, value in (("lines", lines), ("equipment", equipment), ("skins", data.master["skins"])):
        code += "local " + name + "=" + literal(value) + "\n"
    result = execute(library, code + (HERE / "replay_emission.lua").read_text("utf8"))
    if result != dict(cues=cues, targets=len(targets), restored=cues, cancelled=cues):
        raise ValueError("Incomplete pulse playback")
    return result


def verify(project, library):
    data = Catalog(project)
    extra = ("episodes",) if data.master.get("episodes") else ()
    if data.master.get("episodes", {}).get("series"):
        extra += ("special",)
    runtime = data.runtime("novel", *extra, "conversation", "direction", "scenario_effects")
    view = data.view["novel"]
    projection, native = view["directions"]["projection"], view["screenEffects"]
    components = data.bindings()
    if ("azure.camera" not in components[native["camera"]["node"]] or
            any("azure.audio-source" not in components[data.view["mixer"]["channels"][slot]]
                for slot in ("stage", "voice", "system"))):
        raise ValueError("Missing native camera or audio binding")
    if len({data.view["mixer"]["channels"][slot] for slot in ("stage", "voice", "system")}) != 3:
        raise ValueError("Shared transient audio channels")
    noise = data.view["mixer"]["noise"]
    sources = {k["id"]: k["components"] for k in data.scene["nodes"]}
    clips = {k["key"]: k["asset"] for k in data.master["interaction"]}
    if len({row["node"] for row in noise.values()}) != 4:
        raise ValueError("Missing dedicated effect routes")
    for route in noise.values():
        node = sources[route["node"]]
        item = node["azure.audio-source"]["data"]
        if (item["asset"] != clips[route["sound"]] or "azure.audio-mix" not in node
                or any(item[k] for k in ("enabled", "loop", "autoplay"))):
            raise ValueError("Invalid screen sound binding")
        data.asset(item["asset"])
    for clip in [*data.master["sounds"].values(), *(e["asset"] for e in data.master["system"])]:
        data.asset(clip)
    mounted, = [n for n in data.scene["nodes"] if "azure.screen-blackout" in n["components"]]
    volume = projection["opening"]["volume"]
    track = native["camera"]["blur"]
    component = mounted["components"]["azure.screen-blur"]["data"]
    if (component["weight"] != 0 or component["radius"] != min(12, volume["blurIntensity"])
            or any(track[k] != volume[k] for k in ("duration", "keys"))):
        raise ValueError("Opening blur does not match the source track")
    maps = set()
    for name in ("glitch", "chromatic", "noise", "frame-hold", "blackout", "move"):
        item = mounted["components"]["azure.screen-" + name]["data"]
        if any(item.get(field) for field in ("active", "blind", "cameraActive", "opacity", "ratio", "unstable")):
            raise ValueError("Active screen state on launch")
        maps.update(v for v in item.values() if isinstance(v, str) and v.startswith("assets:/"))
    for ref in maps:
        data.asset(ref)
    result = replay(runtime, data.master, library, native, projection)
    if result["noiseLayers"] != len(noise) or result["blurKeys"] != len(volume["keys"]):
        raise ValueError("Incomplete presentation coverage")
    result["emissions"] = emissions(data, library, runtime, sources)
    return dict(host="Lua/service", verifiedPublishedScripts=True, results=result, hashes=data.hashes,
                maps=len(maps), frames=len(native["camera"]["samples"]), states=projection["phases"], noise=noise)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(args.project, args.lua), indent=2))
