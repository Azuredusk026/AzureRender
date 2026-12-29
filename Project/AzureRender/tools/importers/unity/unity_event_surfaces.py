"""Compile component-owned game object switches into disjoint visibility sets for the same rig."""
from collections import defaultdict, deque
import re

from unity_costume import _body
from unity_launch import _code
from unity_source import local


def _one(items, what):
    values = list(items)
    if len(values) != 1:
        raise ValueError("Missing or ambiguous visibility " + what)
    return values[0]


def _changes(code, text, trail=()):
    """Expand only direct setters, null guards on the same object and parameterless helpers."""
    pattern = r"(\w+)(?:\.gameObject)?\.SetActive\((?:value:)?(true|false)\);"
    result = {}
    while text:
        if guard := re.match(r"if\((\w+)!=null\)\{([^{}]+)\}", text):
            assignment = re.fullmatch(pattern, guard[2])
            if not assignment or assignment[1] != guard[1]:
                raise ValueError("Unsupported visibility guard")
            text = guard[2]+text[guard.end():]
        if setter := re.match(pattern, text):
            result[setter[1]] = setter[2] == "true"
            text = text[setter.end():]
        elif helper := re.match(r"(\w+)\(\);", text):
            if helper[1] in trail or len(trail) >= 12:
                raise ValueError("Recursive visibility helper")
            result.update(_changes(code, _body(code, helper[1]), (*trail, helper[1])))
            text = text[helper.end():]
        else:
            raise ValueError("Unsupported visibility method")
    return result


def _branches(code, text, enum, selector):
    branch = re.fullmatch(r"([^{}]*)switch\("+selector+r"\)\{([^{}]*)\}", text)
    if not branch:
        raise ValueError("Expected visibility variant switch")
    common = _changes(code, branch[1])
    cases = {}
    for item in branch[2].split("break;"):
        if not item:
            continue
        head = re.fullmatch(r"case"+enum+r"\.(\w+):(.+)", item)
        if not head or head[1] in cases:
            raise ValueError("Unsupported visibility branch")
        cases[head[1]] = {**common, **_changes(code, head[2])}
    return cases


def _choice(parent, selector, field, kinds, motion):
    selected = []
    for key in re.findall(r"bool(\w+)\(\)\{", parent):
        method = _body(parent.replace("bool"+key+"()", "void"+key+"()"), key)
        if not method.startswith("if("+field+"==null){returnfalse;}"):
            continue
        match = re.search(r"(\w+)="+kinds+r"\.(\w+);(?:"+field+r"\.\w+\(\);)?returntrue;$", method)
        call = _one(re.findall(field+r"\.(\w+)\(\)", method), "activation")
        if match:
            selected.append((match[2], call))
    key, call = _one(selected, field+" selector")
    expr = _one(re.findall(motion+r"(\w+)=\w+switch\{([^{}]*"+kinds+r"\."+key+
                           r"=>[^{}]+)\};", selector), "motion selector")
    if ".ChangeAnimation("+expr[0]+");" not in selector:
        raise ValueError("Missing activation motion")
    result = _one(re.findall(kinds+r"\."+key+r"=>([^,]+),", expr[1]), field+" target")
    return call, result


def controller(parent, child, selector, field, kinds, motion, events):
    """Resolve forwarded methods, explicit story activation and the selected variant's return motion."""
    if not all(re.fullmatch(r"\w+", x) for x in (field, kinds, motion)):
        raise ValueError("Invalid visibility controller")
    root, code, decision = map(_code, (parent, child, selector))
    reset = _one(re.findall(field+r"\.(\w+)\(\);", _body(root, "DeactivateAllObject")), field+" reset")
    off = _changes(code, _body(code, reset))
    if not off or any(off.values()):
        raise ValueError("Incomplete visibility reset")
    method, target = _choice(root, decision, field, kinds, motion)
    call = _body(re.sub(r"bool"+method+r"\(\)", "void"+method+"()", code), method)
    init, key = _one(re.findall(r"(\w+)\((\w*)\);(?:returntrue;)?$", call), "activation helper")
    direct = re.fullmatch(r"(?:\w+\.)?"+motion+r"\.(\w+)", target)
    if direct and not key:
        variants = {"": direct[1]}
        switches = {"": _changes(code, _body(code, init))}
    else:
        resolver = re.fullmatch(r"\w+\.(\w+)\(\)", target)
        if not resolver or not key:
            raise ValueError("Missing variant selector")
        kind, arg = _one(re.findall(r"void"+init+r"\((\w+?)(\w+)\)\{[^{}]*switch\((\2)\)",
                                    code), "variant enum")[:2]
        mapping = _one(re.findall(motion+resolver[1]+r"\(\)\{return"+key+r"switch\{([^{}]+)\};", code),
                       "variant motion")
        members = re.findall(kind+r"\.(\w+)=>(?:\w+\.)?"+motion+r"\.(\w+),", mapping)
        variants = dict(members)
        switches = _branches(code, _body(code, init, kind+arg), kind, arg)
        if not variants or len(members) != len(variants) or switches.keys() != variants.keys():
            raise ValueError("Variant coverage mismatch")
    callbacks, starts = {}, {}
    for name, forwarded in re.findall(r"void(\w+)\(\)\{"+field+r"\.(\w+)\(\);\}", root):
        if name not in events:
            continue
        body = _body(code, forwarded)
        if key:
            chosen = re.fullmatch(init+r"\("+kind+r"\.(\w+)\);"+key+"="+kind+r"\.\1;", body)
            if chosen:
                starts[name] = chosen[1]
                continue
            actions = _branches(code, body, kind, key)
        else:
            actions = {"": _changes(code, body)}
        if actions.keys() != variants.keys():
            raise ValueError("Missing visibility branch " + name)
        callbacks[name] = actions
    rules = [*switches.values(), *(q for table in callbacks.values() for q in table.values())]
    if (not callbacks or set(starts.values()) - variants.keys() or any(not v or v.keys()-off.keys() for v in rules)
            or {k for row in rules for k, show in row.items() if show} != off.keys()):
        raise ValueError("Visibility events disagree with declared parts")
    return dict(variants=variants, initial=switches, actions=callbacks, starts=starts, reset=sorted(off))

def sequence(graph, parameter, plan):
    """Propagate visible parts at state entry and at each marker. Reject inconsistent joins."""
    definitions = {row["name"]: row["clip"] for row in graph["states"] if "clip" in row}
    rows, links, changes = defaultdict(list), defaultdict(list), defaultdict(dict)
    callbacks = plan["actions"].keys() | plan["starts"].keys()
    pending, markers = deque(), set()
    for track in graph.get("eventTracks", ()):
        clip = track["clip"]
        for event in track["events"]:
            name = event["name"]
            if name in callbacks:
                rows[clip].append((event["seconds"], event["ordinal"], name))
                markers.add((clip, event["ordinal"]))
            if name in plan["starts"]:
                for state, index in definitions.items():
                    if index == clip:
                        pending.append((state, plan["starts"][name], ()))
    for edge in graph.get("timeline", ()):
        links[edge["from"]].append(edge["to"])
    for edge in graph.get("transitions", ()):
        if edge.get("conditions") and all(q["parameter"] == parameter for q in edge["conditions"]):
            links[edge["from"]].append(edge["to"])
    for key, name in plan["variants"].items():
        state = _one((s for s in definitions if s.split("/")[-1] == name), "initial state "+name)
        active = tuple(sorted(k for k, v in plan["initial"][key].items() if v))
        pending.append((state, key, active))
    cells, seen, poses = [[]], {}, {}

    def position(active):
        value = sorted(active)
        if value not in cells:
            if len(cells) >= 32:
                raise ValueError("Too many visibility states")
            cells.append(value)
        return cells.index(value)

    while pending:
        state, key, value = pending.popleft()
        if state in seen:
            if seen[state] != (key, value):
                raise ValueError("Conflicting visibility paths for "+state)
            continue
        seen[state] = (key, value)
        poses[state] = position(value)
        clip, active = definitions[state], set(value)
        for _, ordinal, name in sorted(rows[clip]):
            if name in plan["starts"]:
                active.clear()
                key = plan["starts"][name]
                edits = plan["initial"][key]
            else:
                edits = plan["actions"][name][key]
            for field, enabled in edits.items():
                if enabled:
                    active.add(field)
                else:
                    active.discard(field)
            if state in changes[name]:
                raise ValueError("Ambiguous visibility event "+name)
            changes[name][state] = position(active)
            markers.discard((clip, ordinal))
        if active:
            for target in links[state]:
                if target in definitions and target.rpartition("/")[0] == state.rpartition("/")[0]:
                    pending.append((target, key, tuple(sorted(active))))
    if markers or callbacks != changes.keys() or sorted(set().union(*cells)) != plan["reset"]:
        raise ValueError("Incomplete visibility event graph")
    return poses, dict(changes), cells

def bind_surfaces(assembly, rig, props, config, events, actions, axes, parts):
    compiler = assembly.compiler
    project = compiler.project
    rule = config["eventSurfaces"]

    def source(path):
        path = path.resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected a component script in Unity Assets")
        return project.read(path).decode("utf-8-sig")

    selector = source(project.root / rule["selector"])
    owner = source(project.root / config["objectSource"])
    result = {}
    for field in rule["controllers"]:
        doc = compiler.docs[local(props[field])].data
        child = source(project.resolve(doc["m_Script"]))
        plan = controller(owner, child, selector, field, rule["enum"], config["enum"], events)
        poses, callbacks, cells = sequence(rig.patch["graph"], config["input"], plan)
        if field in axes or poses.keys() & result.keys():
            raise ValueError("Overlapping visibility controller " + field)
        members = {}
        for name in plan["reset"]:
            rows = list(parts(assembly, doc[name]))
            indices = []
            for row in rows:
                index = row.get("meshNode")
                if (index is None or row["node"] != rig.patch["host"]
                        or "mesh" not in rig.model["nodes"][index]):
                    raise ValueError("Expected a rig surface for " + name)
                indices.append(index)
            if not indices or any(set(indices) & set(other) for other in members.values()):
                raise ValueError("Missing or duplicate parts for "+name)
            members[name] = indices
        slot = max([*assembly.groups.keys(), *rig.axes.keys()], default=0)+1
        choices = [sorted(i for key in group for i in members[key]) for group in cells]
        axis = dict(slot=slot, initial=0)
        if rule.get("kinds"):
            from unity_prop_variants import bind
            choices, axis["variants"] = bind(assembly, rig, doc, child, plan, choices, parts)
        rig.axes[slot] = dict(slot=slot, choices=choices, initial=0)
        axes[field] = dict(count=len(choices), **axis)
        result.update({state: dict(role=field, index=index) for state, index in poses.items()})
        for event, values in callbacks.items():
            patch = actions.setdefault(event, {}).setdefault("parts", {})
            if patch.keys() & values.keys():
                raise ValueError("Conflicting visibility command " + event)
            patch.update(values)
    return result
