"""Audit the published prop controllers with the native base graph and the actor's real event rows."""
from collections import defaultdict
from catalog_evidence import HERE, literal
from speech_evidence import events, native_replay


def _program(graph, actions, samples, initial):
    clips = {q["name"]: q["clip"] for q in graph["states"] if "clip" in q}
    paths, via = {}, {}
    for name, action in actions.items():
        if action.get("payload"):
            paths[name] = []
        elif action.get("state"):
            paths[name] = [(initial, action["state"])]
        else:
            key, = [k for k, value in action["fields"] if value is True]
            trigger = dict(parameter=key, op="==", value=True)
            paths[name] = [(q["from"], q["to"]) for q in graph["transitions"] if q.get("conditions") == [trigger]]
        for src, dst in paths[name]:
            if src == initial:
                for edge in graph.get("timeline", []):
                    if edge["from"] == dst:
                        via[edge["to"]] = name
    for name, action in actions.items():
        if names := action.get("payload"):
            if set(names) != {event[6] for event in samples[name]}:
                raise ValueError("Incomplete animator state payloads for " + name)
            for event in samples[name]:
                yield dict(event=event, state=event[6], clip=clips[event[6]], direct=True, transient=True)
            continue
        targets = [pair for pair in paths[name] if pair[0] == initial]
        if not targets:
            targets = [pair for pair in paths[name] if pair[0] in via]
        if len(targets) != 1 or not samples[name]:
            raise ValueError("Missing or ambiguous companion test path: " + name)
        src, dst = targets[0]
        for event in samples[name]:
            result = dict(event=event, state=dst, clip=clips[dst], direct="state" in action)
            if src != initial:
                result.update({"from": src, "lead": samples[via[src]][0]})
            yield result


def verify(data, level, tables, library, setup, executable):
    mounts = {n["id"]: n["components"]["azure.animator"]["data"]["asset"]
              for n in level["nodes"] if "azure.animator" in n["components"]}
    actor = tables["canvas"]["actor"]
    samples, groups, toggles = defaultdict(list), defaultdict(dict), {}
    seen = set()
    for event in events(data.load(mounts[actor["node"]])):
        key = event[13], event[2]
        action = actor["events"].get(event[0], {})
        for node in action.get("shown", []):
            if action.get("joint", {}).get("visible") is False:
                toggles.setdefault(node, event)
        if key not in seen and "animator" in action:
            samples[event[0]].append(event)
            seen.add(key)
    for name, action in actor["events"].items():
        if "animator" in action:
            for node in action["animator"]["nodes"]:
                groups[node][name] = action["animator"]
    poses = {}
    for pair in actor.get("cycle", {}).get("alternating", []):
        if "pose" in pair:
            pose = pair["pose"]
            for node in actor["events"][pose["event"]]["animator"]["nodes"]:
                if node in poses or pair["actions"][pair["initial"]-1]["event"] == pose["event"]:
                    raise ValueError("Ambiguous initial companion state")
                poses[node] = pose["clipState"]
    records = {}
    if not groups:
        raise ValueError("No companion controller")
    for node, actions in sorted(groups.items()):
        graph = data.load(mounts[node])
        initial, seek = graph["initial"], None
        if node in poses:
            seek, = [q for q in graph.get("timeline", []) if q["from"] == initial]
            if (seek["to"] != poses[node] or seek["afterSeconds"] or seek["blendSeconds"]
                    or not 0 < seek["startSeconds"] <= 600):
                raise ValueError("Invalid immediate companion seek for " + node)
            initial = seek["to"]
        program = list(_program(graph, actions, samples, initial))
        code = setup + "local subject=" + literal(node) + "\nlocal program=" + literal(program) + "\n"
        if seek:
            code += "local entryPose=" + literal(seek) + "\n"
        if node in toggles:
            code += "local showProp=" + literal(toggles[node]) + "\n"
        code += (HERE / "replay_event_animators.lua").read_text("utf8")
        record = native_replay(executable, library, graph, code)
        linked = sum(len(samples[k]) for k, v in actions.items() if len(v["nodes"]) > 1)
        if (record["rows"] != len(program) or record["links"] != linked
                or record["interrupts"] != int(node in toggles)):
            raise ValueError("Incomplete linked controller events for " + node)
        if seek:
            record["entryPose"] = seek
        records[node] = record
    return dict(graphs=records, handlers=len(samples), markers=len(seen))
