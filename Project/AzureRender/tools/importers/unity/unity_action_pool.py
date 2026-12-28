"""Compile a weighted selector whose actions own serialized timers and counters."""
from __future__ import annotations

import re

from unity_launch import _code
from unity_motion_weights import _motion, _number, _one, _require, _span, _timer
from unity_source import local


def _cell(script):
    code = _code(script)
    kind = _one(r"class(\w+)\{", code)[1]
    signature = r"floatUpdatePossibilityAmount\(float(\w+)\)\{float(\w+)=\1\*(\w+);"
    update = _one(signature + r"if\((\w+)\.IsElapsedTargetTime\(\)\)\{(\w+)\+=\2;\}return\2;\}", code)
    _, _, gain, timer, amount = update.groups()
    debit = _one(r"floatUseAction\(\)\{float(\w+)=" + amount + r"\*(\w+);" + amount
                 + r"-=\1;" + timer + r"\.SetTargetSeconds\((\w+)\);" + timer + r"\.Watch.Restart\(\);return\1;\}", code)
    _require("voidInitAll(){"+amount+"=0f;InitStopWatch();}" in code)
    _require("voidInitStopWatch(){"+timer+".Watch.Stop();"+timer+".SetTargetSeconds(0f);}" in code)
    return kind, amount, gain, debit[2], debit[3]


def _looks(code, exit_body, table, motions):
    number = r"([0-9]*\.?[0-9]+)f?"
    zoom = r"ChangeLookScaleAnimation\(" + number + "," + number + r"\);"

    def read(scale, duration):
        _require(0 <= float(scale) <= 1 and 0 < float(duration) <= 600)
        return [float(scale), float(duration)]

    result = {"exit": read(*_one(zoom, exit_body).groups())}
    for branches, scale, duration in re.findall(r"((?:case[\w.]+:)+)[\w.]*" + zoom + "break;", code):
        for name in re.findall(r"case(?:\w+\.)+(\w+):", branches):
            key = str(table.ids[name]) if name in table.ids else None
            _require(key and key not in result)
            result[key] = read(scale, duration)
    _require(set(result) == {"exit", *(str(table.ids[k]) for k in motions)})
    return result


def action_pool(controller, helper, source, table, parameter):
    code = _code(controller)
    kind, amount, add, take, pause = _cell(helper)
    selector = _one(r"float(\w+)=(\w+)((?:\+\w+\." + amount + r")+);float(\w+)=Random\.Range\(0f?,\1\);", code)
    _, base, suffix, roll = selector.groups()
    order = [name.split(".")[0] for name in suffix[1:].split("+")]
    _require(len(set(order)) == len(order))
    init = _one(r"voidOnRegisterToStateMachine\(\)\{([^{}]+)\}", code)[1]
    exit_body = _one(r"voidOnExit\([^()]*\)\{([^{}]+)\}", code)[1]
    initial = _number(source, _one(base+r"=(\w+);", init)[1], 1e9)
    _require(initial > 0)
    branches = _one("if\\(" + roll + "<"+base+r"\)\{(\w+)=(?:\w+\.)+(\w+);([^{}]+)\}(.+?)return\1;", code)
    key, first, gains, rest = branches.groups()
    timer = _one(r"(\w+)\.ChangeTargetSecondsForRandom\(", gains)[1]
    interval = _span(source, _timer(gains, timer))
    deltas = re.findall(r"float(\w+)=(\w+)\.UpdatePossibilityAmount\("+base+r"\);", gains)
    _require([name for _, name in deltas] == order and len(set(k for k, _ in deltas)) == len(order))
    _require(base+"-="+"+".join(k for k, _ in deltas)+";" in gains)
    idle, names, choices, total = table.motion(first), [first], [], base
    for i, field in enumerate(order):
        _require(kind+field+";" in code and field+".InitAll();" in init and field+".InitStopWatch();" in exit_body)
        total += "+"+field+"."+amount
        prefix = "else" + ("if("+roll+"<"+total+")" if i+1 < len(order) else "")
        branch = re.match(re.escape(prefix+"{"+key+"=")+r"(?:\w+\.)+(\w+);float(\w+)="+field
                          +r"\.UseAction\(\);"+base+r"\+=\2;([^{}]+)\}", rest)
        _require(branch)
        name, _, delay = branch.groups()
        names.append(name)
        values = source.get(field)
        _require(isinstance(values, dict))
        row = _motion(table, name, parameter, idle["state"], allow_finite=True)
        _require(not row.get("trigger"))
        if not table.states[row["state"]].get("loop"):
            row["finite"] = True
        row.update(add=_number(values, add, 1), take=_number(values, take, 1),
                   cooldown=_span(values, pause, True), delay=_span(source, _timer(delay, timer)))
        choices.append(row)
        rest = rest[branch.end():]
    _require(not rest and len(set(names)) == len(names) and sum(r["add"] for r in choices) <= 1)
    looks = _looks(code, exit_body, table, names)
    return idle, dict(initial=initial, interval=interval, persistent=True, looks=looks, choices=choices)


def invitation(project, rule, ai, docs, table, parameter):
    source = docs[local(ai[rule["controller"]])].data
    controller = project.resolve(source["m_Script"])
    helper = (project.root / rule["parameterSource"]).resolve(strict=True)

    def code(path):
        _require(path.is_relative_to(project.assets) and path.suffix == ".cs" and path.stat().st_size <= 1 << 20)
        return project.read(path).decode("utf-8-sig")

    return action_pool(code(controller), code(helper), source, table, parameter)


def mount_guide(canvas, rule, view, ids):
    """Preserve the source hierarchy, pivot and sprite references, initially collapsed."""
    docs = canvas.documents
    matches = [item.data for item in docs.values() if all(name in item.data for name in rule.values())]
    if len(matches) != 1:
        raise ValueError("Missing or ambiguous invitation guide")
    guide = matches[0]
    root = local(guide["m_GameObject"])
    key, = [k for k, item in canvas.transforms.items() if local(item.data["m_GameObject"]) == root]
    parent = canvas.transforms[local(canvas.transforms[key].data["m_Father"])].data
    image = docs[local(guide[rule["image"]])].data
    target = "unity-"+local(image["m_GameObject"])
    normal = guide[rule["normal"]]
    if ("unity-"+root in ids or target in ids or image["m_Sprite"] != normal
            or local(parent["m_GameObject"]) != canvas.options["canvas"]):
        raise ValueError("Expected an unmounted invitation image on the active Canvas")
    options = canvas.options
    count = len(canvas.controls)
    try:
        canvas.options = dict(options, initiallyHidden=[*options.get("initiallyHidden", ()), root])
        markup = canvas.node(key, (canvas.layout.extent, [1., 1.]))
    finally:
        canvas.options = options
    controls = canvas.controls[count:]
    for row in controls:
        if row["id"] in ids or row["initiallyVisible"] or row["kind"] not in ("container", "image"):
            raise ValueError("Expected a hidden, non-interactive guide")
        ids.add(row["id"])
    icon, = [c for c in controls if c["id"] == target]
    special = canvas.resolver(guide[rule["special"]])
    if not icon.get("texture") or not special:
        raise ValueError("Missing invitation texture")
    view["guide"] = dict(id="unity-"+root, image=target+"-graphic", normal="assets:/"+icon["texture"],
                         special="assets:/"+special)
    if options.get("guideAnimation"):
        from unity_sprite_sequence import animate
        animate(canvas, view["guide"], icon, options["guideAnimation"])
    return markup
