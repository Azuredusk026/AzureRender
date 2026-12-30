"""Bind a selected two-state prop to the source Animator.Play(..., 0, 1f) pose."""
import re

from unity_costume import _body


def _one(values, label):
    entries = list(values)
    if len(entries) != 1:
        raise ValueError("Expected one initial companion " + label)
    return entries[0]


def entry(code, rule, field, kind, positions, actions):
    choice = rule["initialPose"]
    if (not isinstance(choice, dict) or set(choice) != {"method", "state"} or choice["state"] not in positions
            or not isinstance(choice["method"], str) or not re.fullmatch(r"\w+", choice["method"])):
        raise ValueError("Invalid initial companion pose")
    method = choice["method"]
    owner = _one(rule.get("controllers", []), "Animator")
    switch = re.fullmatch(r"switch\(" + re.escape(field) + r"\)\{([^{}]+)}", _body(code, method))
    if not switch:
        raise ValueError("Missing immediate companion switch")
    case = (r"case" + re.escape(kind) + r"\.(\w+):" + re.escape(owner)
            + r'\.Play\("([^"\\?]+)",0,1(?:\.0+)?f?\);break;')
    branches = re.findall(case, switch[1])
    clips = dict(branches)
    if (re.sub(case, "", switch[1]) or len(branches) != len(positions) or set(clips) != set(positions)
            or len(set(clips.values())) != len(positions)):
        raise ValueError("Incomplete or ambiguous immediate companion switch")
    index = positions.index(choice["state"])
    # The next timed action leaves the selected pose. Setup still owns the timer.
    return 2 - index, dict(choice, event=actions[index]["event"], clipState=clips[choice["state"]])


def _seek(patch, target, trigger):
    graph, model = patch["graph"], patch["model"]
    name = "@entry/" + target
    state = _one((s for s in graph["states"] if s["name"] == target), "state")
    clip = state.get("clip")
    if (graph["schemaVersion"] < 3 or "state" in patch or state.get("loop", True)
            or any(s["name"] == name for s in graph["states"])
            or type(clip) is not int or not 0 <= clip < len(model["animations"])):
        raise ValueError("Immediate pose requires a unique, non-looping companion clip")
    condition = dict(parameter=trigger, op="==", value=True)
    destinations = [e["to"] for e in graph["transitions"]
                    if e["from"] == graph["initial"] and e.get("conditions") == [condition]]
    if destinations != [target]:
        raise ValueError("Play target and companion event dispatch disagree")
    times = [model["accessors"][s["input"]]["max"][0] for s in model["animations"][clip]["samplers"]]
    if not times or not all(0 <= v <= 600 for v in times) or not max(times):
        raise ValueError("Invalid companion timeline")
    # Only the entry has a seek. Future transitions use the unmodified controller.
    graph["states"].append(dict(state, name=name))
    graph.setdefault("timeline", []).append({"from": name, "to": target, "afterSeconds": 0.,
                                            "startSeconds": max(times), "blendSeconds": 0.})
    graph["initial"] = patch["state"] = name


def bind_poses(assembly, pairs, actions):
    for item in pairs:
        if "pose" not in item:
            continue
        pose = item["pose"]
        group = actions.get(pose["event"], {}).get("animator", {})
        if not group.get("nodes"):
            raise ValueError("Missing companion pose event")
        trigger = _one((k for k, v in group["fields"] if v is True), "trigger")
        for node in group["nodes"]:
            meshes = {r["mesh"] for r in assembly.rows.values() if r.get("node") == node and r.get("mesh")}
            patch = assembly.get_rig(dict(node=node, mesh=_one(meshes, "renderer")))
            _seek(patch, pose["clipState"], trigger)
