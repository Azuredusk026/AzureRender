"""Exercise the motion and speech endpoints with the exported Animator event payloads."""
import json

from catalog_evidence import HERE, execute, literal


def events(graph):
    states = {}
    for state in graph["states"]:
        states.setdefault(state["clip"], []).append(state["name"])
    for track in graph["eventTracks"]:
        for event in track["events"]:
            body = [event[k] for k in ("name", "source", "ordinal", "sourceSeconds", "intParameter", "floatParameter")]
            body.extend([event["data"] or "", event["data"] is not None,
                         json.dumps(event["objectReferenceParameter"], separators=(",", ":")), event["messageOptions"]])
            for state in states[track["clip"]]:
                yield [*body, state, event["seconds"], event["seconds"], track["clip"]]


def replay(data, level, tables, library, setup):
    master, actor = tables["master"], tables["canvas"]["actor"]
    owner, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(owner["components"]["azure.animator"]["data"]["asset"])
    recorded = list(events(graph))
    motions = {k: v["voice"] for k, v in actor["events"].items() if "voice" in v}
    rows = []
    for name, plan in motions.items():
        found = [e for e in recorded if e[0] == name]
        if not found:
            raise ValueError("Missing source event for " + name)
        for index in plan["choices"]:
            book = master["chapters"][index-1]
            voice, = book["rows"]
            data.raw(master["voices"][voice["text"]])
        rows.extend(found)
    if not motions:
        raise ValueError("No compiled motion speech")
    code = setup + "local samples=" + literal(rows) + "\n"
    result = execute(library, code + (HERE / "replay_speech.lua").read_text("utf8"))
    count = sum(len(motions[row[0]]["choices"]) for row in rows)
    if result["plays"] != count or result["suppressed"] != count or result["samples"] != len(rows):
        raise ValueError("Missing speech or overlapping audio")
    return dict(methods=len(motions), choices=sum(len(q["choices"]) for q in motions.values()), **result)


def timer(data, tables, library, setup):
    master = tables["master"]
    plan = master["timerSpeech"]
    pools = [row[mode] for phase in ("begin", "rest", "finish") for row in plan[phase]
             for mode in ("interval", "elapsed") if mode in row]
    ids = [i for pool in pools for i in pool]
    assets = {master["voices"][master["chapters"][i-1]["rows"][0]["text"]] for i in ids}
    for asset in sorted(assets):
        data.raw(asset)
    result = execute(library, setup + (HERE / "replay_timer_speech.lua").read_text("utf8"))
    if (len(set(ids)) != len(ids) or result["groups"] != len(pools)
            or result["instructions"] != len(ids) or result["assets"] != len(assets)):
        raise ValueError("Incomplete or duplicated timer voice selection")
    return result


def native_replay(executable, library, graph, code):
    from hashlib import sha256
    import os
    import subprocess

    host = executable.resolve(strict=True)
    dll = library.resolve(strict=True)
    command = json.dumps(graph, separators=(",", ":"), allow_nan=False) + "\n" + code
    env = dict(os.environ, PATH=str(dll.parent) + os.pathsep + os.environ.get("PATH", ""))
    completed = subprocess.run([str(host)], input=command.encode("utf8"), cwd=host.parent, env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
    if completed.returncode:
        raise ValueError("Animator replay failed " + str(completed.returncode) + " "
                         + completed.stderr.decode("utf8", "replace")[-600:])
    return dict(executable=sha256(host.read_bytes()).hexdigest(), lua=sha256(dll.read_bytes()).hexdigest(),
                **json.loads(completed.stdout))


def timed(data, level, tables, library, setup, executable):
    master, actor = tables["master"], tables["canvas"]["actor"]
    owner, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(owner["components"]["azure.animator"]["data"]["asset"])
    welcome = actor["conversation"]["welcome"]
    greeting = {n for k, items in welcome["pools"].items() if k != welcome["same"] for n in items}
    plan = actor["voiceTiming"]
    cases, assets, lines = [], set(), []
    immediate, after = 0, 0
    for i, book in enumerate(master["chapters"], 1):
        for j, row in enumerate(book["rows"], 1):
            if row["op"] != plan["command"]:
                continue
            lines.append(row["line"])
            cases.append(dict(index=i, position=j, greeting=i in greeting))
            assets.add(master["voices"][row["text"]])
            if row["body"] == plan["skip"]:
                immediate += 1
            elif int(row["args"][1]) == plan["after"]:
                after += 1
    for asset in sorted(assets):
        data.raw(asset)
    code = setup + "local cases=" + literal(cases) + "\n" + (HERE / "replay_voice_timing.lua").read_text("utf8")
    result = native_replay(executable, library, graph, code)
    if (not cases or result["spoken"] != len(cases) or result["entered"] != len(cases)-immediate
            or result["synced"] != len(cases)-immediate-after or [v[0] for v in result["traces"]] != lines):
        raise ValueError("Incomplete Animator timing replay")
    return dict(assets=len(assets), immediate=immediate, after=after, **result)


def poses(data, level, tables, library, setup, executable):
    """Compare mounted actor, gear and checkpoint recovery to the published native body graph."""
    from route_evidence import catalog_rows, paths
    master, canvas = tables["master"], tables["canvas"]
    actor = canvas["actor"]
    owner, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(owner["components"]["azure.animator"]["data"]["asset"])
    by_name = {q["name"]: q["clip"] for q in graph["states"] if "clip" in q}
    ids = {b["id"]: i for i, b in enumerate(master["chapters"], 1)}
    programs = [dict(index=ids[b["id"]], paths=list(paths(b, set(), set())))
                for b in catalog_rows(master, canvas["novel"])]
    code = setup + "local programs=" + literal(programs) + "\nlocal clipsByName=" + literal(by_name) + "\n"
    result = native_replay(executable, library, graph, code + (HERE / "replay_story_pose.lua").read_text("utf8"))
    if (not programs or result["books"] != len(programs)
            or result["routes"] != sum(len(q["paths"]) for q in programs)
            or result["choices"] != sum(len(p["trace"]) for q in programs for p in q["paths"])
            or result["restored"]+result["routes"] != result["released"]
            or not 0 < result["withProps"] <= result["posed"] <= result["restored"]):
        raise ValueError("Incomplete story pose replay")
    return dict(entries=len(actor["objects"]["entryStates"]), **result)


def interactions(data, level, tables, library, setup):
    master, actor = tables["master"], tables["canvas"]["actor"]
    owner, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(owner["components"]["azure.animator"]["data"]["asset"])
    plan = master["motionAudio"]
    for item in master["interaction"]:
        data.raw(item["asset"])
    handlers = {name for name, event in actor["events"].items() if event.get("interaction") == name}
    markers = {(q["clip"], e["ordinal"]) for q in graph["eventTracks"] for e in q["events"]
               if e["name"] in plan["events"]}
    samples = [row for row in events(graph) if row[0] in handlers]
    if (not handlers or handlers != {e[0] for e in samples} or markers != {(e[13], e[2]) for e in samples}
            or not handlers <= plan["events"].keys()):
        raise ValueError("Unbound animation sound event")
    code = setup + "local samples=" + literal(samples) + "\n"
    result = execute(library, code + (HERE / "replay_motion_audio.lua").read_text("utf8"))
    if result["events"] != len(samples) or not all(result[k] > 0 for k in ("explicit", "layers", "blocked", "stops")):
        raise ValueError("Incomplete interaction sound replay")
    return dict(handlers=len(handlers), markers=len(markers), nodes=len(plan["sounds"]), **result)


def activity_replay(data, level, tables, library, setup, executable):
    """Play the HUD clocks, check settled work and follow each weighted action through the graph."""
    actor = tables["canvas"]["actor"]
    node, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(node["components"]["azure.animator"]["data"]["asset"])
    code = setup + (HERE/"replay_activity.lua").read_text("utf8")
    result = native_replay(executable, library, graph, code)
    choices = [q for plan in actor["weights"].values() for q in plan["choices"] if q["add"] > 0]
    clips = {q["clip"] for q in graph["states"] if "clip" in q}
    if (result["weighted"] != len(choices) or result["phases"] != 8 or result["voices"] != result["phases"]
            or not result["trace"] or any(index not in clips for _, index in result["trace"])):
        raise ValueError("Incomplete activity or timer playback")
    return result


def departures(data, level, tables, library, setup, executable):
    """Follow every food variant, return voice pool and sofa gesture on the imported graph."""
    canvas, plan = tables["canvas"], tables["master"]["departures"]
    actor = canvas["actor"]
    node, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(node["components"]["azure.animator"]["data"]["asset"])
    script = (HERE/"replay_departures.lua").read_text("utf8")
    result = native_replay(executable, library, graph, setup + script)
    bindings = actor["departures"]
    count = sum(len(canvas["equipment"]["props"][group["role"]]["variants"]["styles"])
                for group in bindings["groups"].values())
    phrases = set(plan["voices"]).union(*(row["voices"] for row in plan["choices"]))
    if (result["trips"] != result["restored"] or result["styles"] != count or not count
            or result["gestures"] != len(bindings["weights"]["choices"]) or result["phrases"] != len(phrases)
            or result["voices"] < result["trips"] + count or not result["sounds"] or not result["events"]):
        raise ValueError("Incomplete departure routes")
    return result


def activity_cycle(data, level, tables, library, setup, executable):
    """Measure each scheduled role, actual desk path and intermediate skin on the mounted graph."""
    canvas = tables["canvas"]
    actor = canvas["actor"]
    node, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(node["components"]["azure.animator"]["data"]["asset"])
    code = setup + (HERE/"replay_activity_cycle.lua").read_text("utf8")
    result = native_replay(executable, library, graph, code)
    plan = actor["cycle"]
    choices = [q for item in plan["rows"].values() for q in item.get("weights", {}).get("choices", ())
               if q["add"] > 0]
    slots = [g for g in canvas["equipment"]["groups"] if g.get("sites")]
    expected = dict(activities=len(plan["work"])+len(plan["rest"]), gestures=len(choices),
                    flips=sum("repeatGesture" in q for q in choices), desks=sum(map(len, plan["paths"].values())),
                    surfaces=sum(len(group["keys"]) for group in slots), wakes=2, drinks=3, maker=1,
                    interludes=len(plan["wild"]), alternating=2*len(plan.get("alternating", ())))
    if (not slots or any(result[k] != v for k, v in expected.items()) or
            not result["events"] or not result["wakeVoices"] or result["voices"] < result["wakeVoices"]):
        raise ValueError("Incomplete activity cycle or prop transfer")
    return result
