"""Read candidate shuffles, transition routing and state components from a serialized AI selector."""
import operator
import re

from unity_activity_pairs import companions
from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members
from unity_motion_weights import _number, _one, _span
from unity_source import local


def _check(ok, role):
    if not ok:
        raise ValueError("Unresolved actor cycle " + role)


def candidates(script, name):
    text = _body(_code(script), name)
    row = re.fullmatch(r"(\w+)=newList<(\w+\.ActionStateType)>\{([\w.,]+)};ShuffleUtils\.Shuffle\(\1\);", text)
    _check(row, name)
    items = row[3].rstrip(",").split(",")
    _check(len(set(items)) == len(items) and all(q.rpartition(".")[0] == row[2] for q in items), name)
    return [item.rsplit(".", 1)[1] for item in items]


def registration(actor):
    values = enum_members(actor, "ActionStateType")
    text = _code(actor)
    found = {}
    for field, kind, number in re.findall(
            r"_actionStateMachine\.Add\((\w+)\);_actionStateMachine\.AddAnyTransition<(\w+)>\((\d+)\);", text):
        name = values.get(int(number))
        _check(name and name not in found and "private"+kind+field+";" in text, field)
        found[name] = field, kind
    _check(found, "state dispatch")
    return found


def durations(script, fields):
    text = _code(script)
    switch, lo, hi = _one(r"switch\(_currentBreak\)\{([^{}]+)}_changeBreakTimeMinutes=(?:UnityEngine\.)?"
                          r"Random\.Range\((\w+),(\w+)\);", text).groups()
    times = {}
    for case in switch.removesuffix("break;").split("break;"):
        row = re.fullmatch(r"case\w+\.ActionStateType\.(\w+):"+lo+r"=(\w+);"+hi+r"=(\w+);", case)
        _check(row and row[1] not in times, "duration")
        times[row[1]] = [v*60 for v in _span(fields, row[2]+","+row[3])]
    return times


def desk_paths(script, keys):
    text = _one(r"switch\(_currentWork\)\{((?:[^{}]|\{[^{}]*})*)}", _code(script))[1]
    actions, result = set(), {}
    while text:
        outer = re.match(r"case\w+\.ActionStateType\.(\w+):switch\(_nextWork\)\{([^{}]+)}break;", text)
        _check(outer and outer[1] in keys and outer[1] not in result, "desk origin")
        cells = result[outer[1]] = {}
        for case in outer[2].removesuffix("break;").split("break;"):
            target = re.fullmatch(r"case\w+\.ActionStateType\.(\w+):\w+=\w+\.ActionStateType\.(\w+);", case)
            _check(target and target[1] not in cells and target[2] not in actions, "desk destination")
            cells[target[1]] = target[2]
            actions.add(target[2])
        _check(cells.keys() == set(keys)-{outer[1]}, "desk targets")
        text = text[outer.end():]
    _check(result.keys() == set(keys), "desk coverage")
    return result


_OPS = {"==": operator.eq, "!=": operator.ne, ">": operator.gt, "<": operator.lt,
        ">=": operator.ge, "<=": operator.le}


def route(graph, origin, parameter, value, *, terminal=None):
    """Follow only unconditional edges and transitions with a single known parameter."""
    loops = {q["name"] for q in graph["states"] if q.get("loop")}
    states = []
    here = origin
    while True:
        targets = [q["to"] for q in graph["timeline"] if q["from"] == here and not q.get("conditions")]
        for q in graph["transitions"]:
            if q["from"] == here and q.get("conditions") and all(c["parameter"] == parameter and
                    c["op"] in _OPS and _OPS[c["op"]](value, c["value"]) for c in q["conditions"]):
                targets.append(q["to"])
        _check(len(set(targets)) == 1, "path from " + here)
        here = targets[0]
        _check(here != origin and here not in states and not here.startswith("@"), "path to " + here)
        states.append(here)
        if (here == terminal if terminal else here in loops):
            return states


def schedule(script, row, enum):
    """Derive every role from its conditions and target rather than an ordinal or label."""
    text = _code(script).replace("UnityEngine.Random.", "Random.")
    work, rests, first = [candidates(text, name) for name in (
        "InitCandidateWorkList", "InitCandidateBreakList", "SetupCandidateBreakList")]
    lengths = durations(text, row)
    _check(set(rests) == lengths.keys() and set(first) <= lengths.keys(), "break candidates")
    setup = _body(text, "Setup")
    desk = re.findall(r"caseDeskType\.(\w+):result=\w+\.ActionStateType\.(\w+);break;", text)
    by_mode = {target: key for key, target in desk}
    _check(len(desk) == len(set(by_mode.values())) == len(by_mode) and by_mode.keys() == set(work), "desk types")
    hot = _one(r"if\(\w+\.Drinks.IsNeedPourHotDrinks\(\)\)\{return\w+\.ActionStateType\.(\w+);}", text)[1]
    limited, mode = _one(r"if\(_nextBreak==\w+\.ActionStateType\.(\w+)&&\w+\.DeskType!=DeskType\.(\w+)\)", text).groups()
    sleep, ratio = _one(r"if\(_candidateBreakList\[0\]==\w+\.ActionStateType\.(\w+)&&"
                        r"Random.Range\(1,101\)>(\w+)\)", text).groups()
    _check({hot, limited, sleep} <= lengths.keys() and mode in by_mode.values(), "restricted break")
    delay, click = _one(r"TotalSeconds<\(double\)(\w+)\)&&\(float\)Random.Range\(1,101\)<=(\w+)\)", text).groups()
    ratio_key = _one(r"float(\w+)=Random.Range\(0f,100f\);if\(\(_currentWork==\w+\.ActionStateType\.None\|\|"
                     r"\1<=(\w+)\)&&_changeLayoutDelayStopWatch.IsElapsedTargetTime\(\)\)", text)[2]
    clock = _one(r"_changeLayoutDelayStopWatch.SetTargetSeconds\((\w+)\);", setup)[1]
    chance = _one(r"if\(Random.Range\(1,101\)<=(\w+)\)", text)[1]
    cooldown, lo, hi = _one(r"TotalMinutes>=\(double\)(\w+)\)\{LastUseWildMotionDateTime=DateTime.Now;"
                            r"return\(\w+\.ActionStateType\)Random.Range\((\d+),(\d+)\);", text).groups()
    _check(int(lo) < int(hi) and int(hi)-int(lo) <= len(enum), "interludes")
    wild = [enum.get(k) for k in range(int(lo), int(hi))]
    _check(all(wild) and len(set(wild)) == len(wild), "interlude action IDs")
    return dict(work=work, rest=rests, first=first, seconds=lengths, desk=by_mode, hot=hot, sleep=sleep,
                sleepChance=_number(row, ratio, 100), restricted=limited, requiredDesk=mode,
                clickDelay=_number(row, delay, 86400), clickChance=_number(row, click, 100),
                changeDelay=_number(row, clock, 86400), changeChance=_number(row, ratio_key, 100),
                paths=desk_paths(text, work), wild=wild, wait=60*_number(row, cooldown, 1440),
                chance=_number(row, chance, 100))


_CHANGE = r"base\.Owner\.HeroineService\.ChangeAnimation\(HeroineService\.AnimationType\.(\w+)\);"


def enter(script):
    return _body(_code(script), "OnEnter", "[^()]*")


def transition(script, table):
    text = _code(script)
    name = _one(_CHANGE, enter(text))[1]
    duration = float(_one(r"Wait(?:Until)?WithTimeout\(\(\)=>base.Owner.HeroineService.IsEndAnimation\("
                          r"HeroineService.AnimationType\."+name+r"\.ToString\(\)\),([\d.]+)f,", text)[1])
    _check(0 < duration <= 120, "transition timeout")
    return dict(table.motion(name), timeout=duration)


def base_state(script, table):
    text = enter(script)
    music = re.fullmatch(r"if\(Random.Range\(1,101\)<=(\d+)\)\{"+_CHANGE+r"\}else\{"+_CHANGE+r"\}", text)
    if music:
        _check(int(music[1]) <= 100, "activity probability")
        return dict(base=table.motion(music[2]), alternative=table.motion(music[3]), probability=int(music[1]))
    keys = re.findall(_CHANGE, text)
    if len(keys) == 2:
        _check("IsNeedPourHotDrinks()" in text and "}else{" in text, "refill entry")
        return dict(base=table.motion(keys[1]), refill=table.reference(keys[0]))
    _check(len(keys) == 1, "entry")
    if "InitSleepFlg();" in text:
        # The sleep controller's base loop is unnamed. Only its transition to falling asleep identifies it.
        action = _one(r"if\(\w+>=100f\)\{\w+=HeroineService.AnimationType\.(\w+);base.Owner.ActivateSleepFlg\(\);",
                      _code(script))[1]
        return dict(key=keys[0], falling=action)
    return dict(base=table.motion(keys[0]))


def collect(compiler, ai, config, table, objects):
    project = compiler.project
    cfg = compiler.runtime_config["masterCatalog"]
    actor = project.read(project.root / cfg["timerSelectors"]["actor"]).decode("utf-8-sig")
    states = registration(actor)

    def source(field, kind):
        doc = compiler.docs[local(ai[field])].data
        file = project.resolve(doc["m_Script"])
        _check(file.suffix == ".cs" and file.stem == kind, field)
        return doc, project.read(file).decode("utf-8-sig")

    selector = config["cycle"]
    doc, script = source(selector, _one(r"private(\w+)"+re.escape(selector)+";", _code(actor))[1])
    result = schedule(script, doc, enum_members(actor, "ActionStateType"))
    parts = {key: source(*states[key]) for key in [*result["work"], *result["rest"]]}
    modes = result["desk"]
    _check(set(modes.values()) == objects["modes"].keys(), "desk modes")
    result["initial"] = {k: _one_name(n for n in keys if states[n][0] == config[k]["controller"])
                         for k, keys in (("work", result["work"]), ("rest", result["first"]))}
    result["home"] = _one_name(key for key, mode in modes.items() if mode == objects["initial"])
    for changes in result["paths"].values():
        for target, key in changes.items():
            motion = transition(source(*states[key])[1], table)
            clip = table.states[motion["state"]]["clip"]
            events = [e["name"] for item in table.graph["eventTracks"] if item["clip"] == clip for e in item["events"]]
            _check(any(objects["targets"].get(name) == modes[target] for name in events), key)
            changes[target] = motion

    def action_motion(key):
        _check(key in states, "interlude transition")
        return transition(source(*states[key])[1], table)

    result["wild"] = [action_motion(key) for key in result["wild"]]
    pairs = companions(compiler, ai, config, script, action_motion, table)
    if pairs:
        result["alternating"] = pairs
    return result, parts


def _one_name(items):
    matches = list(items)
    _check(len(matches) == 1, "initial state")
    return matches[0]
