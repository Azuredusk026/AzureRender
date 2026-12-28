"""Build lazy, stable audio routes from the selected project's imported clip tables."""
from hashlib import sha256

from unity_music import mount_source
from unity_source import component


def mixer_options(options):
    if not options or not options.get("mixer"):
        return options
    master = options["master"]
    spec = options["mixer"]
    loops = [x["key"] for x in master.get("loops", ())]
    entries = [x["loop"] for x in master.get("environments", ()) if "loop" in x]
    if len(set(loops)) != len(loops) or sorted(loops) != sorted(entries):
        raise ValueError("Expected a unique environment per audio loop")
    groups = {role: master["mix"][name] for role, name in spec["groups"].items()}
    channels = {}
    for name, table in (("voice", "voices"), ("system", "system"), ("interaction", "interaction"),
                        ("event", "events"), ("direction", "direction")):
        if master.get(table):
            channels[name] = "mix-" + name
    if options.get("story", {}).get("shelves") and loops:
        channels["scenery"] = "mix-scenery"
    if options.get("tracks"):
        channels["music"] = "unity-playlist"
    if options.get("chimes"):
        channels["timer"] = options["chimes"]["node"]
    ids = {key: "mix-loop-" + sha256(key.encode("utf8")).hexdigest()[:18] for key in loops}
    assigned = list(ids.values()) + list(channels.values())
    if len(assigned) != len(set(assigned)):
        raise ValueError("Duplicate mixer node")
    if not set(spec.get("cues", {}).values()) <= {row["key"] for row in master.get("system", ())}:
        raise ValueError("Unknown system cue")
    if not (set(channels) - {"event", "direction", "scenery"}) <= groups.keys() or (loops and "ambient" not in groups):
        raise ValueError("Missing audio mix bus")
    return dict(options, mixerGraph={"loops": ids, "channels": channels, "groups": groups,
                                    "cues": spec.get("cues", {}), "effects": spec.get("effects", {})})


def mount_mixer(nodes, options):
    # Music and the current timer keep their original transport. Only active
    # environment tracks are opened by the native audio decoder.
    graph = (options or {}).get("mixerGraph")
    if not graph:
        return
    master = options["master"]
    defaults = {r["key"]: r["asset"] for r in master.get("loops", ())}
    routes = [(node, defaults[key], True) for key, node in graph["loops"].items()]
    initial = {}
    for bus, node in graph["channels"].items():
        if bus in ("music", "timer"):
            continue
        table = master[{"voice": "voices", "event": "events", "scenery": "loops"}.get(bus, bus)]
        asset = table[min(table)] if bus == "voice" else table[0]["asset"]
        initial[node] = asset
    routes.extend((node, asset, False) for node, asset in initial.items())
    by_id = {n["id"]: n for n in nodes}
    for key, asset, loop in routes:
        mount_source(nodes, key, key, "unityMixer", asset, 1.0)
        node = by_id.get(key, nodes[-1])
        node["components"]["azure.audio-source"]["data"].update(enabled=False, loop=loop)
        by_id[key] = node
    for key in [*graph["loops"].values(), *graph["channels"].values()]:
        node = by_id[key]
        if "azure.audio-source" not in node["components"]:
            raise ValueError("Unbound mixer channel " + key)
        node["components"]["azure.audio-mix"] = component(
            "azure.audio-mix", {"master": .5, "gain": .5, "muted": False})
