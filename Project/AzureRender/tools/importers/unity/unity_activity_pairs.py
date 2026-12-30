"""Compile alternating prop actions and their event-driven timer from a Unity selector."""
import re

from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members
from unity_source import local


def _match(pattern, text):
    rows = list(re.finditer(pattern, text))
    if len(rows) != 1:
        raise ValueError("Expected an unambiguous timed companion action")
    return rows[0]


def _compact(text):
    return _code(text).replace("UnityEngine.Random.", "Random.")


def bindings(selector, host, rules):
    """Only consider pure calls inside the chance gate, ahead of the ordinary cooldown."""
    code, parent = _compact(selector), _code(host)
    gate = re.search(r"if\(Random\.Range\(1,101\)<=\w+\)\{", code)
    if not gate:
        return []
    prefix, end, _ = code[gate.end():].partition("if((DateTime.Now-")
    if not end or prefix.count("{") != prefix.count("}"):
        return []
    result = []
    for path, predicate, choice in re.findall(
            r"if\((\w+(?:\.\w+)*)\.(\w+)\(\)\)\{return\1\.(\w+)\(\);}", prefix):
        for rule in rules:
            field = rule.get("via")
            if not field or not rule.get("dispatch"):
                continue
            forward = r"\(\)\{return" + re.escape(field) + r"\.(\w+)\(\);}"
            ready = re.findall("bool" + predicate + forward, parent)
            select = re.findall(r"\.ActionStateType" + choice + forward, parent)
            if ready and select:
                if len(ready) != 1 or len(select) != 1 or any(r[0]["via"] == field for r in result):
                    raise ValueError("Ambiguous timed companion forwarder")
                result.append((rule, ready[0], select[0]))
    return result


def _intervals(code, predicate, method):
    stamp, delay = _match("bool" + predicate + r"\(\)\{if\(\(DateTime\.Now-(\w+)\)\.TotalMinutes"
                          r">=\(double\)(\w+)\)\{returntrue;}returnfalse;}", code).groups()
    timer = delay + r"=Random\.Range\(([\d.]+)f,([\d.]+)f\);"
    update = _match(r"^if\((\w+)\)\{" + timer + r"\1=false;}else\{" + timer +
                    "}" + stamp + r"=DateTime\.Now;$", _body(code, method))
    flag, *values = update.groups()
    reset = _body(code, "Setup")
    if not reset.endswith(delay + "=0f;" + flag + "=true;"):
        raise ValueError("Unsupported initial companion timer")
    seconds = [float(v) * 60 for v in values]
    if not all(0 <= low <= high <= 86400 for low, high in (seconds[:2], seconds[2:])):
        raise ValueError("Invalid companion timer interval")
    return seconds[:2], seconds[2:]


def pair(source, rule, predicate, choose, resolve):
    code = _compact(source)
    state, kind, active, first, second = _match(
        r"\.ActionStateType" + choose + r"\(\)\{if\((\w+)!=(\w+)\.(\w+)\)\{"
        r"return\w+\.ActionStateType\.(\w+);}return\w+\.ActionStateType\.(\w+);}", code).groups()
    values = enum_members(source, kind)
    if (len(values) != 2 or 0 not in values or active not in values.values() or first == second or
            "private" + kind + state + ";" not in code):
        raise ValueError("Unsupported initial companion state")
    timers, actions = set(), []
    other, = set(values.values()) - {active}
    for key, value in ((first, active), (second, other)):
        motion, markers = resolve(key)
        marker, method = _match(
            r"void(\w+)\(\)\{" + re.escape(rule["dispatch"]) + r"\(" + re.escape(rule["enum"]) + r"\.\w+\);" +
            state + "=" + kind + r"\." + value + r";(\w+)\(\);}", code).groups()
        hits = [ev["seconds"] for ev in markers if ev["name"] == marker]
        if len(hits) != 1 or not 0 <= hits[0] <= motion["duration"]:
            raise ValueError("Missing or ambiguous companion animation event")
        timers.add(method)
        actions.append(dict(motion, event=marker))
    if len(timers) != 1:
        raise ValueError("Expected a shared companion timer")
    early, later = _intervals(code, predicate, timers.pop())
    if actions[0]["value"] == actions[1]["value"]:
        raise ValueError("Companion actions share a motion")
    result = {"initial": 2 if values[0] == active else 1, "actions": actions, "first": early, "repeat": later}
    if "initialPose" in rule:
        from unity_companion_pose import entry
        result["initial"], result["pose"] = entry(code, rule, state, kind, (active, other), actions)
    return result


def companions(compiler, ai, config, selector, motion, table):
    rules = config.get("eventAnimators", [])
    if not any(rule.get("via") for rule in rules):
        return []
    project = compiler.project
    host = project.read(project.root / config["objectSource"]).decode("utf-8-sig")
    props = compiler.docs[local(ai[config["objects"]])].data

    def resolve(key):
        row = motion(key)
        clip = table.states[row["state"]]["clip"]
        return row, [ev for track in table.graph["eventTracks"] if track["clip"] == clip for ev in track["events"]]

    result = []
    for rule, predicate, choose in bindings(selector, host, rules):
        field = rule["via"]
        owner = compiler.docs[local(props[field])].data
        source = project.read(project.resolve(owner["m_Script"])).decode("utf-8-sig")
        item = pair(source, rule, predicate, choose, resolve)
        for action in item["actions"]:
            event = action["event"]
            if f"void{event}(){{{field}.{event}();}}" not in _code(host):
                raise ValueError("Missing companion event forwarder " + event)
        result.append(item)
    return result
