"""Compile serialized timer modes, editable templates and guarded setters as data."""
from __future__ import annotations

import re

from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members
from unity_source import local


def _match(pattern, code):
    matches = list(re.finditer(pattern, code))
    if len(matches) != 1:
        raise ValueError("Missing or ambiguous timer operation " + pattern)
    return matches[0]


def _modes(scripts, spec, data, parent):
    kind = _match(r"\benum\s+(\w+)\b", scripts["modes"])[1]
    names = {name: value for value, name in enum_members(scripts["modes"], kind).items()}
    if set(spec) != {"interval", "elapsed"} or len(names) != 2 or set(names) != set(spec.values()):
        raise ValueError("Expected two distinct timer modes")
    field = _match(r"\[ES3Serializable\]public" + kind + r"(\w+);", data)[1]
    initial = _match(field + "=" + kind + r"\.(\w+);", data)[1]
    switch = _match(r"switch\([\w.]+\." + field + r"\)\{(case\w+\.\w+:\w+\.Deactivate\(\);[^{}]*)}", parent)[1]
    pairs = {}
    for key, name in spec.items():
        arm = _match("case" + kind + r"\." + name + r":(\w+)\.Deactivate\(\);(\w+)\.Activate\(\);break;", switch)
        pairs[key] = arm.groups()
    if initial not in names or pairs["interval"] != pairs["elapsed"][::-1] or len(set(pairs["interval"])) != 2:
        raise ValueError("Inconsistent timer visibility or serialized mode")
    return dict(modes={k: names[v] for k, v in spec.items()}, defaultMode=names[initial],
                controllers={k: pair[1] for k, pair in pairs.items()})


def _edits(editor):
    entries = re.findall(r"(\w+)\.OnEndEditAsObservable\(\)\.Subscribe\(\(string(\w+)\)=>\{(.*?)\}\)", editor)
    name, editors = [], {}
    for field, arg, block in entries:
        if re.search(r"\.Name=" + arg + r";[\w.]*Save\w*\(\);", block):
            name.append(field)
            continue
        match = _match(r"int\.TryParse\(" + arg + r",outvar(\w+)\)\|\|!IsInputRangeValid\(\1,(\d+)\)\)\{"
                       + field + r"\.SetTextWithoutNotify\((\w+)\.(\w+)\.ToString\(\)\);}"
                       r"else\{\3\.\4=\1;[\w.]*Save\w*\(\);}", block)
        editors[match[4]] = field, int(match[2])
    if len(name) != 1 or len(editors) + 1 != len(entries):
        raise ValueError("Ambiguous timer editor field")
    minimum = _match(r"boolIsInputRangeValid\(int\w+,int\w+,int\w+=(\d+)\)", editor)[1]
    return name[0], editors, int(minimum)


def _range(code, prop):
    body = _body(code, "Set" + prop, r"int\w+")
    check = _match(r"if\((\w+)>=(\d+)\)\{\1=\2;}elseif\(\1<=(\d+)\)\{\1=\3;}"
                   r"[\w.]+\." + prop + r"\.Value=\1;[\w.]+\.Save\w+\(\);", body)
    if not body.startswith("if(IsActiveInput()){") or not body.endswith("}"):
        raise ValueError("Missing idle guard on timer setter")
    return int(check[3]), int(check[2])


def contract(sources, spec):
    """Only accept a closed round trip from constructor through editor, playback, save and restore."""
    code = {k: _code(v) for k, v in sources.items()}
    data = code["data"]
    plan = _modes(sources, spec["modes"], data, code["parent"])
    if "elapsed" in code:
        for event, state in (("Activate", "true"), ("Deactivate", "false")):
            body = _body(code["parent"], event + "TimerSettingMenu")
            group = _match(r"(\w+)\.interactable=" + state + r";\1\.blocksRaycasts=" + state + ";", body)[1]
            if plan.setdefault("group", group) != group:
                raise ValueError("Timer visibility targets different groups")
            callback = "OnStart" if state == "false" else "OnComplete"
            for source in (code["service"], code["elapsed"]):
                _match(callback + r"\w+\.Subscribe\(\([^()]+\)=>\{\w+\." + event + r"TimerSettingMenu\(\);}", source)
    slots = _match(r"(\w+)=newList<(\w+)>\(\);for\(int(\w+)=0;\3<(\d+);\3\+\+\)\{"
                   r"\2(\w+)=new\2\(\);\1\.Add\(\5\);}", data)
    plan["count"] = int(slots[4])
    if not 1 <= plan["count"] <= 32:
        raise ValueError("Unsupported timer template count")
    init = _match(r"public" + slots[2] + r"\(\)\{([^{}]*)}", code["preset"])[1]
    play = _match(r"void\w+\(" + slots[2] + r"(\w+)\)\{([^{}]+?)(\w+)\.Start\w*\(\);}", code["panel"])
    save, restore = _body(data, "SaveReady"), _body(data, "LoadSetup")
    plan["name"], editors, minimum = _edits(code["editor"])
    props = spec["properties"]
    if set(props) != {"loops", "rest", "work"} or len(editors) != len(props) or set(editors) != set(props.values()):
        raise ValueError("Unbound numeric timer property")
    fields = {}
    for role, prop in props.items():
        member = _match(r"(\w+)=" + prop + r"\.Value;", save)[1]
        _match(r"\[ES3Serializable\]privateint" + member + ";", data)
        _match(prop + r"\.Value=" + member + ";", restore)
        _match(play[3] + r"\.Set" + prop + r"\(" + play[1] + r"\." + prop + r"\);", play[2])
        value = int(_match(prop + r"=newReactiveProperty<int>\((\d+)\);", data)[1])
        preset = int(_match(prop + r"=(\d+);", init)[1])
        lo, hi = _range(code["service"], prop)
        field, limit = editors[prop]
        if (lo, hi) != (minimum, limit) or not 1 <= lo <= min(value, preset) <= max(value, preset) <= hi <= 999:
            raise ValueError("Inconsistent timer bounds: " + prop)
        fields[role] = dict(min=lo, max=hi, value=value, preset=preset, input=field)
    return dict(plan, fields=fields)


def bind_inputs(plan, rows):
    keys = {k: v["input"] for k, v in plan["fields"].items()}
    keys["name"] = plan["name"]
    limits, used = {}, set()
    if len(rows) != plan["count"]:
        raise ValueError("Timer slot count does not match saved templates")
    for row in rows:
        for key, prop in keys.items():
            field = row.get(prop)
            if not field or not field["id"] or field["id"] in used or field["numeric"] != (key != "name"):
                raise ValueError("Missing, aliased or incompatible timer input")
            used.add(field["id"])
            length = field["limit"]
            required = len(str(plan["fields"][key]["max"])) if key != "name" else 1
            if not required <= length <= 128 or limits.setdefault(key, length) != length:
                raise ValueError("Inconsistent timer input length")
    return limits


def timer_contract(project, config):
    spec = config["persistence"]
    scripts = {}
    for role, path in spec["sources"].items():
        script = project.root / path
        if script.suffix != ".cs":
            raise ValueError("Expected a timer script in Assets")
        scripts[role] = project.read(script).decode("utf-8-sig")
    plan = contract(scripts, spec)
    plan["prefix"] = "timer/" + (project.root / spec["sources"]["data"]).stem + "/"
    return plan


def bind_storage(canvas, config, plan):
    spec = config["persistence"]
    docs = canvas.documents

    def lookup(ref):
        if not ref or ref.get("guid") or local(ref) not in docs:
            raise ValueError("Missing local timer component")
        return docs[local(ref)].data

    required = {spec["panel"], plan["group"], *plan["controllers"].values()}
    parents = [doc.data for doc in docs.values() if required.issubset(doc.data)]
    if len(parents) != 1:
        raise ValueError("Expected one timer controller")
    parent = parents[0]
    for mode, prop in plan["controllers"].items():
        if local(lookup(parent[prop])["m_GameObject"]) != config[mode]["controller"]:
            raise ValueError("Mismatched serialized timer controller")
    panel = lookup(parent[spec["panel"]])
    slots, fields = [], []
    for ref in panel[spec["rows"]]:
        slot = lookup(ref)
        slots.append(local(slot["m_GameObject"]))
        row = {}
        for field in [plan["name"], *(v["input"] for v in plan["fields"].values())]:
            target = slot.get(field)
            data = lookup(target)
            validation = int(data["m_CharacterValidation"])
            if validation not in (0, 2) or int(data["m_LineType"]) != 0:
                raise ValueError("Unsupported timer text validation")
            row[field] = dict(id=local(target), limit=int(data["m_CharacterLimit"]), numeric=validation == 2)
        fields.append(row)
    if len(slots) != len(set(slots)) or "0" in slots:
        raise ValueError("Invalid timer preset identity")
    return dict(prefix=plan["prefix"], modes=plan["modes"], mode=plan["defaultMode"],
                group=local(lookup(parent[plan["group"]])["m_GameObject"]),
                panel="unity-" + local(panel["m_GameObject"]), slots=slots, lengths=bind_inputs(plan, fields))


def bind_switches(view):
    timers = view.get("timers", {})
    storage = timers.get("storage")
    if not storage:
        return
    if "account" not in view:
        raise ValueError("Timer templates require a profile")
    selectors = {timers[role]["controller"]: mode for role, mode in storage["modes"].items()}
    found = set()
    for switch in view["switches"]:
        show, hide = set(switch["show"]) & selectors.keys(), set(switch["hide"]) & selectors.keys()
        if not show and not hide:
            continue
        if len(show) != 1 or len(hide) != 1 or show & hide or found & show:
            raise ValueError("Ambiguous timer switch")
        switch["timerMode"] = selectors[next(iter(show))]
        found.update(show)
    if found != selectors.keys():
        raise ValueError("Missing timer switch")
