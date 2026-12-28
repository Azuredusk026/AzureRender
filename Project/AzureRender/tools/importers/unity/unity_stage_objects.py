"""Compile immediate companion poses from the same switches used for story entry."""
from __future__ import annotations

import re

from unity_launch import _code


def _one(items, label):
    values = list(items)
    if len(values) != 1:
        raise ValueError("Missing or ambiguous story object " + label)
    return values[0]


def controller(source, motion, ids):
    code = _code(source)
    if "voidImmediateChangeDeskType(" not in code:
        return None
    kind, cases = _one(re.findall(
        r"voidImmediateChangeDeskType\((\w+?)\w+=\1\.\w+\)\{[^{}]+?switch\(\w+\)\{([^{}]+)\}"
        r"\w+\.Play\(currentAnimationType\.ToString\(\),0,1f?\);\}", code), "immediate switch")
    arms = re.findall(r"case" + kind + r"\.(\w+):(\w+)\(\);currentAnimationType=(\w+)\.(\w+);break;", cases)
    enum = _one({arm[2] for arm in arms}, "companion animation type")
    states = {mode: state for mode, _, _, state in arms}
    if (len(states) != len(arms) or len(set(states.values())) != len(arms)
            or cases.count("case") != len(arms)):
        raise ValueError("Ambiguous immediate pose")
    targets = {}
    pattern = r"void(\w+)\(\)\{[^{}]*?_currentAnimationType=" + enum + r"\.(\w+);_deskType=" + kind + r"\.(\w+);\}"
    for method, state, mode in re.findall(pattern, code):
        if method in targets or method != state or mode not in states:
            raise ValueError("Unknown companion destination")
        targets[method] = mode
    if any(method != state or targets.get(method) != key for key, method, _, state in arms):
        raise ValueError("Conflicting immediate pose and normal transition")
    initial = _one(re.findall(kind + r"_deskType=" + kind + r"\.(\w+);", code), "initial pose")
    if initial not in states:
        raise ValueError("Invalid companion default")
    props = {}
    switch = _one(re.findall(r"voidImmediateChangeDeskUseObjectAnimation\([^()]+\)\{switch\(\w+\)\{([^{}]*)\}\}",
                             code), "carry switch")
    case = r"case(?:\w+\.)*" + re.escape(motion) + r"\.\w+:"
    for block, name in re.findall(r"((?:" + case + r")+)(\w+)\(\);break;", switch):
        for key in re.findall(r"\.(\w+):", block):
            if key not in ids or str(ids[key]) in props:
                raise ValueError("Unknown or repeated stationary motion " + key)
            props[str(ids[key])] = name
    if not props or len(props) != switch.count("case"):
        raise ValueError("Unsupported carry switch")
    return dict(enum=enum, initial=initial, states=states, targets=targets, props=props)


def add_seeks(patch, parameter, modes):
    """Seek on a zero-blend transition. A normal move can follow even for the same clip."""
    model, graph = patch["model"], patch["graph"]
    states = {s["name"]: s for s in graph["states"]}
    param = _one((p for p in graph["parameters"] if p["name"] == parameter and p["type"] == "int"), "input")
    ordinary = {}
    for edge in graph["transitions"]:
        test = _one(edge["conditions"], "condition")
        if (test["parameter"] != parameter or test["op"] != "==" or edge.get("afterSeconds", 0)
                or ordinary.setdefault(test["value"], edge["to"]) != edge["to"]):
            raise ValueError("Expected independent companion transitions")
    codes = set(modes.values())
    if (not modes or len(codes) != len(modes) or codes & {*ordinary, param["default"]}
            or modes.keys() - states.keys() or len(states) != len(graph["states"])):
        raise ValueError("Missing pose or overlapping companion codes")
    arrivals = {}
    for key, code in modes.items():
        state = states[key]
        name = "Immediate_" + key
        if state.get("loop", True) or name in states:
            raise ValueError("Immediate poses require non-looping clips and unique states")
        clip = model["animations"][state["clip"]]
        duration = max(model["accessors"][s["input"]]["max"][0] for s in clip["samplers"])
        if not 0 < duration <= 600:
            raise ValueError("Invalid companion clip duration")
        arrivals[name] = (code, duration)
        graph["states"].append(dict(state, name=name))

    def connect(origin, target, value, start):
        if origin != target:
            graph["transitions"].append({"from": origin, "to": target, "startSeconds": start, "blendSeconds": 0.,
                                         "conditions": [dict(parameter=parameter, op="==", value=value)]})

    for origin in (*states, *arrivals):
        for target, (value, seconds) in arrivals.items():
            connect(origin, target, value, seconds)
        if origin in arrivals:
            for value, target in ordinary.items():
                connect(origin, target, value, 0.)
    if len(graph["transitions"]) > 4096:
        raise ValueError("Too many companion transitions")


def entry_states(table, props):
    """Match Animator.Play short names once. Keep unbound motions on graph transitions."""
    by_name = {}
    for state in table.states:
        by_name.setdefault(state.rsplit("/", 1)[-1], []).append(state)
    result = {}
    for name, value in table.ids.items():
        matches = by_name.get(name, ())
        if name in table.states or len(matches) == 1:
            result[str(value)] = name if name in table.states else matches[0]
    if missing := props.keys() - result.keys():
        raise ValueError("Missing or ambiguous stationary motion " + ", ".join(sorted(missing)))
    return result


def bind_objects(assembly, config, groups, table, actions, master):
    project = assembly.compiler.project
    path = (project.root / config["objectSource"]).resolve(strict=True)
    if path.suffix != ".cs" or not path.is_relative_to(project.assets):
        raise ValueError("Story objects require a behaviour under Assets")
    plan = controller(project.read(path).decode("utf-8-sig"), config["enum"], table.ids)
    if not plan:
        return None
    group, names, _, _ = _one((item for rule, item in zip(config["companions"], groups, strict=True)
                                if rule["enum"] == plan["enum"]), "companion group")
    available = {skin["key"] for skin in master["skins"]}
    requested = {row["args"][0] for book in master["chapters"] for row in book["rows"] if row["op"] == "ChangeLayout"}
    # The reader ignores operands rejected by both enum parsers. Keep those exact names for review.
    ignored = sorted(requested - available - plan["states"].keys())
    if (available & plan["states"].keys()
            or set(plan["props"].values()) - actions.keys() or set(plan["states"].values()) - set(names.values())):
        raise ValueError("Unresolved story object binding")
    base = min(0, *names)
    modes = {v: base-i for i, v in enumerate(plan["states"].values(), 1)}
    for host in group["nodes"]:
        meshes = {row["mesh"] for row in assembly.rows.values() if row.get("node") == host and row.get("mesh")}
        patch = assembly.get_rig(dict(node=host, mesh=_one(meshes, "mesh")))
        add_seeks(patch, group["parameter"], modes)
    return dict(group, initial=plan["initial"], targets=plan["targets"], props=plan["props"], ignoredLayouts=ignored,
                entryStates=entry_states(table, plan["props"]),
                modes={k: modes[v] for k, v in plan["states"].items()})

def cue_timing(project, table, chapters, config):
    """Read the tween default and resolve an explicit end-of-clip wait against the graph."""
    source = (project.root / config["tweenSettings"]).resolve(strict=True)
    if not source.is_relative_to(project.assets) or source.suffix != ".asset":
        raise ValueError("Expected a tween settings asset under Assets")
    default = _one((int(q.data["defaultEaseType"]) for q in project.objects(source).values()
                    if q.kind == "MonoBehaviour" and "defaultEaseType" in q.data), "default easing")
    supported = set(range(1, 8))  # linear, sine and quadratic, in/out/in-out
    if default not in supported:
        raise ValueError("Unsupported default easing")
    seconds = {}
    for chapter in chapters:
        for row in chapter["rows"]:
            if row.get("ease", 0) and row["ease"] not in supported:
                raise ValueError("Unsupported look easing")
            if row["op"] != "ChangeMotion":
                continue
            lead, tail = map(float, row["args"][:2])
            if not 0 <= lead <= 600 or not (tail == -1 or 0 <= tail <= 600):
                raise ValueError("Invalid motion duration")
            if tail == -1:
                name = _one((name for name, n in table.ids.items() if n == row["body"]), "motion to await")
                seconds[str(row["body"])] = min(30., table.motion(name)["duration"])
    return dict(defaultEase=default, motionSeconds=seconds)
