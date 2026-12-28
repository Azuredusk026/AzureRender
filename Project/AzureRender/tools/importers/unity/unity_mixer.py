"""Build lazy, stable audio routes from the selected project's imported clip tables."""
from hashlib import sha256

from unity_music import mount_source
from unity_source import component


def _marker_voices(master, sequences):
    lengths = {c["key"]: c["seconds"] for c in master.get("events", [])}
    voices = 0
    for program in sequences.values():
        duration = program["duration"]
        marks = program["marks"]
        if not 0 < len(marks) <= 2048 or not 0 < duration <= 86400:
            raise ValueError("Unbounded event timeline")
        if any(key not in lengths or not 0 < lengths[key] <= duration for _, key in marks):
            raise ValueError("Unusable timeline clip")
        # Count tails from the previous loop as well as simultaneous markers.
        voices += max(sum((clock - start) % duration < lengths[name] for start, name in marks)
                      for clock, _ in marks)
    if voices > 32:
        raise ValueError("Timeline exceeds the available marker voice pool")
    return ["mix-marker-" + str(i) for i in range(voices)]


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
    if options.get("story", {}).get("shelves"):
        if loops or master.get("events"):
            channels["scenery"] = "mix-scenery"
        if master.get("music"):
            channels["direction"] = "mix-direction"
    if options.get("story", {}).get("directions", {}).get("screen"):
        if "system" not in channels:
            raise ValueError("Screen effects require system audio")
        channels["stage"] = "mix-stage"
    if options.get("tracks"):
        channels["music"] = "unity-playlist"
    if options.get("chimes"):
        channels["timer"] = options["chimes"]["node"]
    ids = {key: "mix-loop-" + sha256(key.encode("utf8")).hexdigest()[:18] for key in loops}
    markers = _marker_voices(master, options.get("sequences", {}))
    sounds = master.get("motionAudio", {}).get("sounds", [])
    effect_nodes = {k: "mix-effect-" + sha256(k.encode("utf8")).hexdigest()[:18] for k in sounds}
    if len(sounds) != len(effect_nodes):
        raise ValueError("Repeated interaction sound")
    assigned = list(ids.values()) + list(channels.values()) + markers + list(effect_nodes.values())
    if len(assigned) != len(set(assigned)):
        raise ValueError("Duplicate mixer node")
    if not set(spec.get("cues", {}).values()) <= {row["key"] for row in master.get("system", ())}:
        raise ValueError("Unknown system cue")
    buses = {"event": "ambient", "direction": "music", "scenery": "ambient", "stage": "system"}
    if not {buses.get(name, name) for name in channels} <= groups.keys() or (loops and "ambient" not in groups):
        raise ValueError("Missing audio mix bus")
    return dict(options, mixerGraph={"loops": ids, "channels": channels, "groups": groups, "markers": markers,
                                    "cues": spec.get("cues", {}), "effects": spec.get("effects", {}),
                                    "effectNodes": effect_nodes})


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
        if bus == "scenery":
            table = master.get("loops") or master["events"]
        elif bus == "direction":
            table = master.get("direction") or master["music"]
        else:
            table = master[{"voice": "voices", "event": "events", "stage": "system"}.get(bus, bus)]
        asset = table[min(table)] if bus == "voice" else table[0]["asset"]
        initial[node] = asset
    beds = graph.get("score", {}).get("beds", [])
    busy = {*graph["channels"].values(), *graph["loops"].values(), *graph.get("markers", [])}
    if beds and (beds[0] != graph["channels"].get("scenery") or len(set(beds)) != len(beds)
                 or busy.intersection(beds[1:])):
        raise ValueError("Expected independent ambient channels")
    for node in beds[1:]:
        initial[node] = initial[beds[0]]
    for node in graph.get("markers", []):
        initial[node] = master["events"][0]["asset"]
    effects = {row["key"]: row["asset"] for row in master.get("interaction", ())}
    voices = []
    for key, node in graph.get("effectNodes", {}).items():
        if node in busy or node in initial or key not in effects or "interaction" not in graph["groups"]:
            raise ValueError("Invalid motion audio route")
        initial[node] = effects[key]
        voices.append(node)
    noise = []
    for row in graph.get("noise", {}).values():
        node = row["node"]
        if node in busy or node in initial or row["sound"] not in effects or "interaction" not in graph["groups"]:
            raise ValueError("Invalid stage audio route")
        initial[node] = effects[row["sound"]]
        noise.append(node)
    routes.extend((node, asset, False) for node, asset in initial.items())
    by_id = {n["id"]: n for n in nodes}
    for key, asset, loop in routes:
        mount_source(nodes, key, key, "unityMixer", asset, 1.0)
        node = by_id.get(key, nodes[-1])
        node["components"]["azure.audio-source"]["data"].update(enabled=False, loop=loop)
        by_id[key] = node
    for key in [*graph["loops"].values(), *graph["channels"].values(), *graph.get("markers", []),
                *beds[1:], *noise, *voices]:
        node = by_id[key]
        if "azure.audio-source" not in node["components"]:
            raise ValueError("Unbound mixer channel " + key)
        node["components"]["azure.audio-mix"] = component(
            "azure.audio-mix", {"master": .5, "gain": .5, "muted": False})
