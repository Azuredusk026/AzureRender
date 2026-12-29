"""Read a weighted idle selector from a MonoBehaviour without evaluating C#."""
from __future__ import annotations

from math import isfinite
import re

from unity_launch import _code


def _require(ok):
    if not ok:
        raise ValueError("Unsupported weighted motion selector")


def _one(pattern, text):
    matches = list(re.finditer(pattern, text))
    _require(len(matches) == 1)
    return matches[0]


def _number(source, key, maximum):
    try:
        value = float(source[key])
    except (KeyError, TypeError, ValueError) as e:
        raise ValueError("Missing or invalid motion weight field " + key) from e
    if not isfinite(value) or not 0 <= value <= maximum:
        raise ValueError("Motion weight out of range " + key)
    return value


def _span(source, fields, allow_zero=False):
    values = [_number(source, k, 86400) for k in fields.split(",")]
    _require(1 <= len(values) <= 2 and values[0] <= values[-1] and (allow_zero or values[0] > 0))
    return [values[0], values[-1]]


def _timer(body, key):
    match = _one(r"(?<!\w)" + re.escape(key) +
                 r"\.(?:SetTargetSeconds\((\w+)\)|ChangeTargetSecondsForRandom\((\w+,\w+)\));", body)
    return match[1] or match[2]


def _transfer(body, account, base):
    delta, fraction = _one(r"float(\w+)=" + account + r"\*(\w+);", body).groups()
    _require(account + "-=" + delta + ";" in body and base + "+=" + delta + ";" in body)
    return fraction


def _payment(code, body, base, clock, counter, source):
    """Recognize direct transfers and a shared helper accepting the same six inputs."""
    call = re.fullmatch(r"(\w+)\(ref(\w+),ref(\w+),(\w+),(\w+),(\w+),(\w+)\);", body)
    if call:
        method, amount, lock, portion, low, high, cooldown = call.groups()
        helper = _one(r"void" + method + r"\(reffloat(\w+),ref(\w+),float(\w+),float(\w+),float(\w+),"
                      r"float(\w+)\)\{([^{}]+)\}", code)
        field, clock_decl, ratio, a, b, pause, operations = helper.groups()
        # Whitespace in C# declarations was normalized, so recover the argument name from its use.
        timer = _one(r"(\w+)\.SetTargetSeconds\(" + pause + r"\);", operations)[1]
        _require(clock_decl.endswith(timer) and len(clock_decl) > len(timer) and timer + ".Watch.Restart();" in operations)
        _require(_transfer(operations, field, base) == ratio and _timer(operations, clock) == a + "," + b)
        delay = low + "," + high
    else:
        amount = _one(r"float\w+=(\w+)\*\w+;", body)[1]
        portion = _transfer(body, amount, base)
        lock = _one(r"(\w+)\.Watch\.Restart\(\);", body)[1]
        cooldown = _timer(body, lock)
        delay = _timer(body, clock) if re.search(r"(?<!\w)"+re.escape(clock)+r"\.", body) else None
    _require(counter.get(amount, (None,))[0] == lock)
    result = dict(add=_number(source, counter[amount][1], 1), take=_number(source, portion, 1),
                  cooldown=_span(source, cooldown, True))
    if delay:
        result["delay"] = _span(source, delay)
    return amount, result


def follow(timeline, start, target):
    """Follow unconditional timed edges. The terminal state belongs to the caller."""
    result = []
    while start != target:
        edges = [q for q in timeline if q["from"] == start and not q.get("conditions")]
        if start in result or len(edges) != 1 or not (0 <= edges[0]["afterSeconds"] <= 600):
            raise ValueError("Missing or cyclic animation route from " + start)
        result.append(start)
        start = edges[0]["to"]
    return result


def _motion(table, name, parameter, base, *, allow_finite=False):
    item = table.reference(name)
    trigger = item.get("trigger")
    test = dict(parameter=trigger or parameter, op="==", value=True if trigger else item["value"])
    graph = table.graph
    starts = [edge["to"] for edge in graph["transitions"]
              if edge["from"] == base and edge.get("conditions") == [test]]
    _require(len(starts) == 1 and starts[0] != base)
    if trigger:
        item["path"] = follow(graph["timeline"], starts[0], base)
        return item
    # The loop's name can differ from the enum. Identify the inverse transition.
    test["op"] = "!="
    exits = [q for q in graph["transitions"] if q.get("conditions") == [test]
             and (table.states.get(q["from"], {}).get("loop") or allow_finite and q["from"] == starts[0])]
    if len(exits) != 1:
        raise ValueError("No unique weighted motion loop for " + name)
    state = exits[0]["from"]
    follow(graph["timeline"], exits[0]["to"], base)
    item = table.motion(name, state)
    item["path"] = follow(graph["timeline"], starts[0], state) + [state]
    return item


def motion_weights(script, source, table, parameter, base_motion, *, base_state=None):
    code = _code(script)
    selector = _one(r"float(\w+)=(\w+(?:\+\w+)+);float(\w+)=Random\.Range\(0f?,\1\);", code)
    base, *ordered = selector[2].split("+")
    _require(len(set([base, *ordered])) == len(ordered) + 1)
    enter = _one(r"voidOnEnter\([^()]*\)\{([^{}]*)\}", code)[1]
    initial = _number(source, _one(base + r"=(\w+);", enter)[1], 1e9)
    _require(initial > 0 and all(k+"=0f;" in enter for k in ordered))
    routines = re.findall(r"void(\w+)\(\)\{(\w+)=(?:\w+\.)+(\w+);([^{}]+)\}", code)
    _require(len(routines) == len(ordered) + 1 and len({r[1] for r in routines}) == 1)
    base_routines = [r for r in routines if r[2] == base_motion]
    _require(len(base_routines) == 1)
    default, var, _, gains = base_routines[0]
    clock, interval = _one(r"(\w+)\.ChangeTargetSecondsForRandom\((\w+,\w+)\);", gains).groups()
    if clock+"." in enter:
        _require(_timer(enter, clock) == interval)
    portions = re.findall(r"float(\w+)=\((\w+)\.IsElapsedTargetTime\(\)\?\(" + base + r"\*(\w+)\):0f?\);", gains)
    _require(len(portions) == len(ordered) and len({row[0] for row in portions}) == len(ordered))
    _require(base+"-="+"+".join(row[0] for row in portions)+";" in gains)
    counters = {}
    for amount, timer, key in portions:
        account = _one(r"(\w+)\+=" + amount + ";", gains)[1]
        counters[account] = timer, key
    _require(set(counters) == set(ordered))
    rows, callbacks = {}, {}
    base_state = base_state or table.motion(base_motion)["state"]
    for fn, _, motion, body in routines:
        if motion != base_motion:
            key, row = _payment(code, body, base, clock, counters, source)
            rows[key] = dict(row, **_motion(table, motion, parameter, base_state))
            callbacks[key] = fn
    _require(set(rows) == set(ordered) and sum(r["add"] for r in rows.values()) <= 1)
    _require(len({r["value"] for r in rows.values()}) == len(rows))

    # Compare the ordered branches to the payment functions. Only an unconditional
    # full refund can omit the check, since it leaves no mass during cooldown.
    sample = selector[3]
    prefix = "if(" + sample + "<" + base + "){"+default+"();}"
    branches = _one(re.escape(prefix) + r"(.+?)return" + var + ";", code)[1]
    total = base
    for index, key in enumerate(ordered):
        total += "+" + key
        call = "{" + callbacks[key] + "();}"
        guarded = "if(" + counters[key][0] + ".IsElapsedTargetTime())" + call + "else{" + default + "();}"
        if index+1 < len(ordered):
            test = "elseif(" + sample + "<" + total + ")"
            forms = [test+"{"+guarded+"}", test+call]
        else:
            forms = ["else"+guarded, "else"+call]
        if rows[key]["take"] != 1:
            forms.pop()
        matched = [form for form in forms if branches.startswith(form)]
        _require(len(matched) == 1)
        branches = branches[len(matched[0]):]
    _require(not branches)
    exit_body = re.findall(r"voidOnExit\([^()]*\)\{([^{}]*)\}", code)
    _require(len(exit_body) <= 1)
    if exit_body:
        for k, (counter, _) in counters.items():
            if counter + ".SetTargetSeconds(0f);" not in exit_body[0]:
                rows[k]["keepCooldown"] = True
    return dict(initial=initial, interval=_span(source, interval), delayOnEnter=clock+"." in enter,
                choices=[rows[key] for key in ordered])
