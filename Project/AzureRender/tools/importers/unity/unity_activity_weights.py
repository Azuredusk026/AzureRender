"""Compile inline and local-function weighted controllers, retaining their distinct debit policies."""
import re

from unity_activity_cycle import _check, enter, route
from unity_costume import _body
from unity_launch import _code
from unity_motion_weights import _number, _one, _payment, _span, _timer, _motion


def allocation(source, base, ordered):
    text = _code(source)
    amounts = re.findall(r"float(\w+)=\((\w+)\.IsElapsedTargetTime\(\)\?\("+base+r"\*(\w+)\):0f?\);", text)
    keys, counters = {}, {}
    for amount, watch, field in amounts:
        target = _one(r"(\w+)\+="+amount+";", text)[1]
        keys[amount] = target
        counters[target] = watch, field
    _check(len(amounts) == len(keys) == len(counters) and counters.keys() == set(ordered), "weight additions")
    terms = _one(base+r"-=([\w+]+);", text)[1].split("+")
    _check(len(set(terms)) == len(terms) and set(terms) <= keys.keys(), "base debit")
    return counters, {keys[k] for k in terms}


def variants(expr):
    kind = r"\w+\.AnimationType\."
    if one := re.fullmatch(kind+r"(\w+)", expr):
        return [one[1]], {}
    if toggle := re.fullmatch(r"\((\w+)=\(\(\1=="+kind+r"(\w+)\)\?"+kind+r"(\w+):"+kind+r"\2\)\)", expr):
        _check(toggle[2] != toggle[3], "alternating motion")
        return [toggle[2], toggle[3]], dict(alternate=True)
    chance = re.fullmatch(r"\(\(!\(Random.value<=([\d.]+)f\)\)\?"+kind+r"(\w+):"+kind+r"(\w+)\)", expr)
    _check(chance and 0 <= float(chance[1]) <= 1 and chance[2] != chance[3], "random motion")
    return [chance[3], chance[2]], dict(probability=float(chance[1]))


def action(table, parameter, base, key):
    ref = table.reference(key)
    if ref.get("trigger"):
        return _motion(table, key, parameter, base)
    # Some finite states also have a parameter-controlled exit. Their names are exact enum members.
    targets = [name for name in table.states if name.split("/")[-1] == key]
    terminal = targets[0] if len(targets) == 1 else None
    path = route(table.graph, base, parameter, ref["value"], terminal=terminal)
    return dict(table.motion(key, path[-1]), path=path)


def _arms(code, sample, total, keys):
    """Read the cumulative threshold chain up to its return. Never evaluate an expression."""
    original = _one(r"if\("+sample+"<"+total+r"\)\{(.*?)return(\w+);", code)
    text = original[0].split("return", 1)[0]
    arms = []
    for index, key in enumerate([total, *keys]):
        prefix = "else" if index else ""
        if index:
            total += "+" + key
        label = "if("+sample+"<"+total+")"
        if text.startswith(prefix+label):
            prefix += label
        else:
            _check(index == len(keys), "weighted threshold")
        _check(text.startswith(prefix+"{"), "decision branch")
        part = _body("voidcasebody()"+text[len(prefix):], "casebody")
        arms.append(part)
        text = text[len(prefix)+len(part)+2:]
    if text:
        _check(text == "else{"+arms[0]+"}", "unhandled decision fallthrough")
    return arms, original[2]


def _repeat(code, text, source, key, table, param, state):
    field, amount, low, high = _one(r"^(\w+)=DateTime.Now;(\w+)=Random.Range\((\w+),(\w+)\);$", text).groups()
    trigger = _one(r"GetCurrentAnimationType\(\)==\w+\.AnimationType\."+key+r"&&\(DateTime.Now-"+field+
                   r"\).TotalSeconds>=\(double\)"+amount+r"\)\{\w.+?\.ChangeAnimation\(\w+\.AnimationType\."
                   r"(\w+)\);"+re.escape(text), code)[1]
    move = _motion(table, trigger, param, state)
    _check(move.get("trigger"), "secondary gesture")
    return dict(move, interval=_span(source, low+","+high))


def weighted(script, source, table, parameter, base):
    code = _code(script).replace("UnityEngine.Random.", "Random.")
    selector = _one(r"float(\w+)=(\w+(?:\+\w+)+);float(\w+)=Random.Range\(0f?,\1\);", code)
    budget, *keys = selector[2].split("+")
    arms, result = _arms(code, selector[3], budget, keys)
    first = enter(code)
    last = _body(code, "OnExit", "[^()]*")
    initial = _number(source, _one(budget+r"=(\w+);", first)[1], 1e9)
    _check(initial > 0, "initial weight")
    local = re.fullmatch(r"(\w+)\(\);", arms[0])
    base_body = _body(code, local[1]) if local else arms[0]
    primary = _one(result+r"=\w+\.AnimationType\.(\w+);", base_body)[1]
    _check(table.reference(primary)["value"] == base["value"], "base motion")
    clock = _one(r"(\w+)\.ChangeTargetSecondsForRandom\(", base_body)[1]
    interval = _timer(base_body, clock)
    if clock+"." in first:
        _check(_timer(first, clock) == interval, "entry interval")
    accounts, payments = allocation(base_body, budget, keys)
    rows = []
    for key, body in zip(keys, arms[1:]):
        watch, coefficient = accounts[key]
        rate = _number(source, coefficient, 1)
        if local:
            guard = re.fullmatch(r"if\("+watch+r"\.IsElapsedTargetTime\(\)\)\{(\w+)\(\);(.*)\}else\{"+
                                 re.escape(arms[0])+r"}", body)
            if guard and guard[2]:
                # A disabled branch with a nested gesture counter carries no probability mass.
                _check(rate == 0 and key+"=0f;" in first and key+"-=" in _body(code, guard[1]),
                       "nonzero nested gesture")
                continue
            method = guard[1] if guard else _one(r"^(\w+)\(\);$", body)[1]
            body = _body(code, method)
        match = _one("^"+result+r"=([^;]+);", body)
        options, branch = variants(match[1])
        tail = body[match.end():]
        repeated = ""
        if re.match(r"\w+\(ref", tail):
            end = tail.index(";")+1
            tail, repeated = tail[:end], tail[end:]
        target, entry = _payment(code, tail, budget, clock, accounts, source)
        _check(target == key, "motion account")
        item = action(table, parameter, base["state"], options[0])
        row = dict(entry, **item, **branch)
        if len(options) > 1:
            row["other"] = action(table, parameter, base["state"], options[1])
        if repeated:
            row["repeatGesture"] = _repeat(code, repeated, source, options[0], table, parameter, item["state"])
        if key not in payments:
            row["free"] = True
        if watch+".SetTargetSeconds(0f);" not in last:
            row["keepCooldown"] = True
        if watch+".SetTargetSeconds(" in first:
            row["start"] = _number(source, _timer(first, watch), 86400)
        if key+"=0f;" not in first:
            _check(key in source and float(source[key]) == 0, "carried weight")
            row["carryWeight"] = True
        if not local or not guard:
            row["unguarded"] = True
        rows.append(row)
    _check(rows and sum(q["add"] for q in rows if not q.get("free")) <= 1, "weight capacity")
    return dict(initial=initial, interval=_span(source, interval), delayOnEnter=clock+"." in first, choices=rows)
