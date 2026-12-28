"""Read Animator event forwarding, trigger resets and transient prop visibility from typed methods."""
import json
from pathlib import Path
import re

from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members
from unity_source import local


def _one(matches, description):
    rows = list(matches)
    if len(rows) != 1:
        raise ValueError("Missing or ambiguous object animator " + description)
    return rows[0]


def trigger_plan(source, method, kind, parameter, triggers):
    """Derive the mutually exclusive signals of an integer-driven Animator method."""
    code = _code(source)
    arg = _one(re.findall(r"void"+re.escape(method)+r"\(int(\w+)\)\{", code), method)
    body = _body(code, method, r"int\w+")
    enum = re.escape(kind)
    branch = re.fullmatch(
        enum+r"(?P<key>\w+)=\("+enum+r"\)"+arg+r";switch\((?P=key)\)\{"
        r"(?:case"+enum+r"\.\w+:return;)?(?P<cases>(?:case"+enum+r"\.\w+:)+)"
        r"(?P<reset>\w+)\(\);(?P<owner>\w+)\.SetTrigger\((?P=key)\.ToString\(\)\);break;\}"
        r'(?P=owner)\.SetInteger\("'+re.escape(parameter)+r'",'+arg+r"\);(?:\w+=(?P=key);)?", body)
    if not branch:
        raise ValueError("Unsupported integer animator method " + method)
    names = re.findall(r"case"+enum+r"\.(\w+):", branch["cases"])
    clear = _body(code, branch["reset"])
    pattern = branch["owner"]+r"\.ResetTrigger\("+enum+r"\.(\w+)\.ToString\(\)\);"
    reset = re.findall(pattern, clear)
    selected = {k: v for k, v in triggers.items() if v in names}
    if (re.sub(pattern, "", clear) or len(names) != len(set(names)) or len(names) != len(reset)
            or len(names) != len(selected) or set(names) != set(reset)):
        raise ValueError("Animator trigger cases, parameters and reset list disagree")
    return dict(triggers=selected, resetTriggers=reset)


def _switch(code, method, kind):
    arg = _one(re.findall(r"void" + method + r"\(" + kind + r"(\w+)\)\{", code), method)
    body = _body(code, method, kind+r"\w+")
    reset = re.findall(r"\w+\.ResetTrigger\(" + kind + r"\.(\w+)\.ToString\(\)\);", body)
    body = re.sub(r"\w+\.ResetTrigger\(" + kind + r"\.\w+\.ToString\(\)\);", "", body)
    groups = {}
    switch = re.fullmatch(r"switch\(" + arg + r"\)\{([^{}]+)\}", body)
    if switch:
        for match in switch[1].split("break;"):
            if not match:
                continue
            entry = re.fullmatch(r"((?:case"+kind+r"\.\w+:)+|default:)(.+)", match)
            if not entry:
                raise ValueError("Unknown animator switch branch")
            labels = re.findall(r"case"+kind+r"\.(\w+):", entry[1]) or ["*"]
            for key in labels:
                if key in groups:
                    raise ValueError("Ambiguous object controller branch " + key)
                groups[key] = entry[2]
    else:
        groups["*"] = body
    return arg, reset, groups


def _method(actions, arg, name, value, reset):
    fields = dict.fromkeys(reset, False)
    result = {}
    for call in actions.split(";"):
        if not call:
            continue
        match = re.fullmatch(r'\w+\.SetInteger\("(\w+)",\(int\)' + arg + r'\)', call)
        if match:
            fields[match[1]] = value
        elif re.fullmatch(r"\w+\.SetTrigger\(" + arg + r"\.ToString\(\)\)", call):
            fields[name] = True
        elif re.fullmatch(r"\w+\.Play\(" + arg + r"\.ToString\(\),0,0f?\)", call):
            result["state"] = name
        else:
            raise ValueError("Unknown animator switch action " + call)
    result["fields"] = [[k, v] for k, v in fields.items()]
    return result


def compile_methods(source, rule, events, graphs):
    code = _code(source)
    result = {}
    if "dispatch" in rule:
        method, kind = rule["dispatch"], rule["enum"]
        if not all(re.fullmatch(r"\w+", v) for v in (method, kind)):
            raise ValueError("Invalid component method")
        names = {name: i for i, name in enum_members(source, kind).items()}
        arg, reset, groups = _switch(code, method, kind)
        for event in sorted(events):
            if not re.fullmatch(r"\w+", event) or "void"+event+"(){" not in code:
                continue
            calls = re.findall(method + r"\(" + kind + r"\.(\w+)\);", _body(code, event))
            if not calls:
                continue
            key = _one(calls, event)
            actions = groups.get(key, groups.get("*"))
            if key not in names or not actions:
                raise ValueError("Unresolved companion action " + key)
            result[event] = _method(actions, arg, key, names[key], reset)
    else:
        for event, obj, trigger in re.findall(r'void(\w+)\(\)\{(\w+)\.SetTrigger\("(\w+)"\);\}', code):
            if event in events and obj in rule["controllers"]:
                result[event] = {"fields": [[trigger, True]]}
    if not graphs or not result:
        raise ValueError("No matching companion clips or events")
    for graph in graphs:
        parameters = {row["name"]: row["type"] for row in graph["parameters"]}
        states = {row["name"] for row in graph["states"] if "clip" in row}
        for event, action in result.items():
            if "state" in action and action["state"] not in states:
                raise ValueError("Missing companion state for " + event)
            for key, value in action["fields"]:
                if parameters.get(key) != ("trigger" if type(value) is bool else "int"):
                    raise ValueError("Missing companion parameter " + key)
                if value is True and not any(dict(parameter=key, op="==", value=True) in t.get("conditions", [])
                                             for t in graph["transitions"]):
                    raise ValueError("Unused companion trigger " + key)
    return result


def visibility_methods(source, events, renderers):
    code = _code(source)
    result = {}
    for event in sorted(events):
        if not re.fullmatch(r"\w+", event) or "void"+event+"(){" not in code:
            continue
        body = _body(code, event)
        for field, value in re.findall(r"(\w+)\.enabled=([^;]+);", body):
            if field in renderers:
                if value not in ("true", "false") or field in result.get(event, {}):
                    raise ValueError("Invalid visibility toggle " + event)
                result.setdefault(event, {})[field] = value == "true"
    return result


def _graph(assembly, node):
    data = node["components"]["azure.animator"]["data"]
    folder = assembly.compiler.output
    name = data["asset"].removeprefix("assets:/").removeprefix("choices-")
    path = (folder / name).resolve(strict=True)
    if path.parent != folder.resolve() or path.suffix != ".json":
        raise ValueError("Expected a local companion controller")
    return json.loads(path.read_bytes())


def payload_method(parent, source, field, event):
    """Accept a serialized forwarder only when activation and cleanup target the same animator."""
    code = _code(parent)
    method = _one(re.findall(r"void" + re.escape(event) + r"\(string(\w+)\)\{" + re.escape(field)
                            + r"\.(\w+)\(\1\);\}", code), event)[1]
    if field+".Deactivate();" not in _body(code, "DeactivateAllObject"):
        raise ValueError("Missing story prop cleanup")
    child = _code(source)
    animator = _one(re.findall(r"void" + method + r"\(string(\w+)\)\{if\(!(\w+)\.gameObject\.activeSelf\)"
                               r"\{\2\.gameObject\.SetActive\(value:true\);\}\2\.Play\(\1,0,0f\);\}", child),
                    "dynamic prop state")[1]
    if _body(child, "Deactivate") != animator+".gameObject.SetActive(value:false);":
        raise ValueError("Mismatched story prop cleanup")
    return animator


def bind_companions(assembly, props, config, events, actions, parts, graph):
    compiler = assembly.compiler
    project = compiler.project

    def source(path):
        path = Path(path).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected an object controller in Unity Assets")
        return project.read(path).decode("utf-8-sig")

    script = source(project.root / config["objectSource"])
    code = _code(script)
    for rule in config["eventAnimators"]:
        owner, text, forwarded = props, script, events
        if field := rule.get("via"):
            owner = compiler.docs[local(props[field])].data
            text = source(project.resolve(owner["m_Script"]))
            forwarded = {name for name in events if re.fullmatch(r"\w+", name)
                         and f"void{name}(){{{field}.{name}();}}" in code}
        targets = set()
        for key in rule["controllers"]:
            for row in parts(assembly, owner[key]):
                node = assembly.nodes[0][row["node"]]
                if ("azure.animator" in node["components"] and (rule.get("transient") or
                        node["components"]["azure.renderable"]["data"].get("visible", True))):
                    targets.add(row["node"])
        nodes = sorted(targets)
        graphs = [_graph(assembly, assembly.nodes[0][key]) for key in nodes]
        for name, action in compile_methods(text, rule, forwarded, graphs).items():
            event = actions.setdefault(name, {})
            if "group" in event or "animator" in event:
                raise ValueError("Multiple companion bindings for " + name)
            event["animator"] = dict(action, nodes=nodes)

    for role, rule in config.get("joints", {}).items():
        if "alternate" not in rule:
            continue
        root, other, desk = (rule[k] for k in ("source", "alternate", "room"))
        extra = _one(parts(assembly, props[other]), other)
        if extra.get("meshNode") is not None:
            raise ValueError("Expected an independent alternate prop")
        assembly.remember(extra["node"], False)
        renderers = {other: [extra["node"]], desk: [r["node"] for r in parts(assembly, props[desk])]}
        changes = visibility_methods(script, events, {root, other, desk})
        if (not set(rule["events"]) <= changes.keys() or not any(v.get(other) for v in changes.values())):
            raise ValueError("Incomplete alternate prop visibility")
        for name, values in changes.items():
            event = actions.setdefault(name, {})
            if root in values:
                event["joint"] = dict(role=role, visible=values[root])
            for field, nodes in renderers.items():
                if field in values:
                    key = "shown" if values[field] else "hidden"
                    event[key] = sorted(set(event.get(key, [])) | set(nodes))

    hidden = set()
    for name, _, field in re.findall(r"void(\w+)\(string(\w+)\)\{(\w+)\.\w+\(\2\);\}", code):
        if name not in events or field not in props:
            continue
        owner = compiler.docs[local(props[field])].data
        child = source(project.resolve(owner["m_Script"]))
        animator = payload_method(script, child, field, name)
        states = {e["data"] for track in graph["eventTracks"] for e in track["events"] if e["name"] == name}
        targets = sorted({r["node"] for r in parts(assembly, owner[animator])})
        if not targets or not states or not all(isinstance(s, str) and s for s in states):
            raise ValueError("Invalid string event binding " + name)
        for node in targets:
            companion = _graph(assembly, assembly.nodes[0][node])
            if states - {r["name"] for r in companion["states"] if "clip" in r}:
                raise ValueError("Missing clip for event payload " + name)
            assembly.remember(node, False)
            hidden.add(node)
        if name in actions:
            raise ValueError("Ambiguous story prop binding " + name)
        actions[name] = dict(shown=targets, animator=dict(nodes=targets, fields=[], payload=dict.fromkeys(sorted(states), True)))
    return sorted(hidden)
