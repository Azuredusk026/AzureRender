"""Join the selector's state components to concrete loops, events and ordered exit paths."""
import re

from unity_activity_cycle import base_state, collect, enter, route, _check, _one_name
from unity_activity_weights import action, allocation, weighted
from unity_costume import _body
from unity_launch import _code
from unity_motion_weights import _number, _one, _payment, _span, _timer


def heat_seconds(script, full):
    clock, minutes = _one(r"boolIsHot\(\)\{if\(_isColdDrink\)\{returnfalse;}if\(_drinkRemainAmount==" +
                          str(full) + r"\)\{float(\w+)=\(Time.time-_lastPourHotDrinkTimeSeconds\)/60f;"
                          r"if\(_lastPourHotDrinkTimeSeconds>=0f&&\1<([\d.]+)f\)\{returntrue;}}returnfalse;}",
                          _code(script)).groups()
    duration = float(minutes)*60
    _check(clock and 0 < duration <= 86400, "hot drink age")
    return duration


def finish_targets(edges, parameter, start, value, expected):
    """Unity evaluates outgoing transitions in order, including multiple matches for one value."""
    guard = [dict(parameter=parameter, op="==", value=value)]
    rows = [q for q in edges if q["from"] == start and q.get("conditions") == guard]
    states = [q["to"] for q in rows]
    _check(expected in states and not any(q.get("afterSeconds") for q in rows), "wake-up exit")
    return states


def sleep_cycle(script, source, table, parameter, entry):
    text = _code(script)
    gain = _one(r"_sleepinessAmount=Mathf.Clamp\(_sleepinessAmount\+(\w+),0f,100f\);", text)[1]
    loss, limit, chance = _one(r"_sleepinessAmount=Mathf.Clamp\(_sleepinessAmount-(\w+),0f,100f\);"
                               r"if\(_sleepinessAmount<(\w+)&&UnityEngine.Random.Range\(1,101\)<=(\w+)\)"
                               r"\{base.Owner.WantChangeBreakAction\(\);}", text).groups()
    delay = _one(r"_animUpdateStopWatch.ChangeTargetSecondsForRandom\((\w+,\w+)\);return\w+;", text)[1]
    jump = _one(r"if\(base.Owner.IsSleeping&&base.Owner.IsWantJumpUp\)\{base.Owner.HeroineService."
                r"ChangeAnimation\(HeroineService.AnimationType\.(\w+)\);", text)[1]
    hold, end = _one(r"awaitUniTask.Delay\(TimeSpan.FromSeconds\(([\d.]+)\)\);base.Owner.HeroineService."
                     r"ChangeAnimation\(HeroineService.AnimationType\.(\w+)\);", text).groups()
    status = re.findall(r'IsEndAnimation\("([^"]+)"\)&&base.Owner.HeroineService.IsFinishedVoice', text)
    edges = table.graph["transitions"]
    target = table.reference(entry["falling"])["value"]
    start = _one_name(q["from"] for q in edges if q.get("conditions") == [
        dict(parameter=parameter, op="==", value=target)])
    base = table.motion(entry["key"], start)
    asleep = action(table, parameter, start, entry["falling"])
    wake = action(table, parameter, asleep["state"], jump)
    final = table.motion(end)
    _check(status == [wake["state"].split("/")[-1], end] and
           'IsCurrentAnimation("'+asleep["state"].split("/")[-1]+'")' in _body_bool(text, "IsPossibleClickReaction"),
           "wake-up voice guards")
    first = finish_targets(edges, parameter, wake["state"], final["value"], final["state"])[0]
    if first != final["state"]:
        exits = [q for q in table.graph["timeline"] if q["from"] == first and not q.get("conditions")]
        _check(len(exits) == 1 and exits[0]["to"].startswith("@") and exits[0]["afterSeconds"] > 0,
               "wake-up early exit")
        final["automatic"] = first
    result = dict(gain=_number(source, gain, 100), loss=_number(source, loss, 100),
                  threshold=_number(source, limit, 100), probability=_number(source, chance, 100),
                  interval=_span(source, delay), hold=float(hold), asleep=asleep, wake=wake, finish=final)
    _check(result["gain"] and result["loss"] and 0 <= result["hold"] <= 60, "sleep clock")
    return dict(base=base, sleep=result)


def _body_bool(text, key):
    return _body(text.replace("bool"+key+"()", "void"+key+"()"), key)


def maker_path(table, parameter, base, refill, guards, sounds):
    start = base["state"]
    path = route(table.graph, start, parameter, refill["value"])
    path += route(table.graph, path[-1], parameter, base["value"], terminal=start)[:-1]
    _check(guards and [q.split("/")[-1] for q in path[:len(guards)]] == guards, "coffee maker return")
    path = path[:len(guards)]
    tracks = {q["clip"]: q["events"] for q in table.graph["eventTracks"]}
    events = [e["name"] for k in path for e in tracks.get(table.states[k]["clip"], [])]
    changes = [key for key in events if sounds["events"].get(key, {}).get("change") == "hot"]
    starts = [key for key in events if sounds["events"].get(key, {}).get("keys")]
    _check(len(changes) == len(starts) == 1 and events.index(starts[0]) < events.index(changes[0]),
           "coffee maker markers")
    return dict(refill, path=path, play=starts[0], fill=changes[0])


def tea_cycle(script, source, table, param, entry, sounds):
    code = _code(script)
    base, sip, stretch = [_body(code, name) for name in ("BaseUpdate", "DrinkTeaUpdate", "StretchUpdate")]
    first = enter(code)
    initial = _one(r"_baseAmount=(\w+);_wantDrinkAmount=0f;_stretchProbability=0f;", first)[1]
    fields, debit = allocation(base, "_baseAmount", ["_wantDrinkAmount"])
    _check(debit and "_isUseStretchByNextDrink=false;" in stretch and
           "if(_isUseStretchByNextDrink){StretchUpdate();return" in code, "tea schedule")
    clock = "_animUpdateStopWatch"
    interval = _timer(base, clock)
    _, payment = _payment(code, sip, "_baseAmount", clock, fields, source)
    rate, hot, cool, warm = _one(
        r"Lotteriea.True\(\(achievement!=null&&achievement.Progress.Value==1\)\?(\w+:\w+)\)\)\{"
        r"\w+=HeroineService.AnimationType\.(\w+);}else\{\w+=HeroineService.AnimationType\.(\w+);}}"
        r"else\{\w+=HeroineService.AnimationType\.(\w+);}", sip).groups()
    watch, increment = _one(r"if\((\w+).IsElapsedTargetTime\(\)\)\{_stretchProbability\+=(\w+);"
                            r"if\(Random.value<=_stretchProbability\)\{_isUseStretchByNextDrink=true;", sip).groups()
    relax = _one(r"\w+=HeroineService.AnimationType\.(\w+);_stretchProbability=0f;", stretch)[1]
    moves = {key: action(table, param, entry["base"]["state"], name)
             for key, name in (("hot", hot), ("cool", cool), ("warm", warm), ("stretch", relax))}
    _check(moves["cool"].get("trigger") and sounds["drink"].get("heat"), "cooling drink")
    guards = re.findall(r'IsCurrentAnimation\("([^"]+)"\)', _body(code, "OnUpdate"))
    maker = maker_path(table, param, entry["base"], entry["refill"], guards, sounds)
    result = dict(initial=_number(source, initial, 1e9), interval=_span(source, interval),
                  rates=[_number(source, v, 1) for v in rate.split(":")], maker=maker,
                  increment=_number(source, increment, 1), rest=_number(source, _timer(stretch, watch), 86400),
                  **payment, **moves)
    _check(result["initial"] > 0, "tea weights")
    return dict(base=entry["base"], tea=result)


def compile_cycle(compiler, ai, config, table, actor, sounds):
    plan, states = collect(compiler, ai, config, table, actor["objects"])
    rows = plan["rows"] = {}
    presets = {name: key for key, name in plan["initial"].items()}
    for key, (source, script) in states.items():
        item = base_state(script, table)
        if key in presets:
            _check(item["base"] == actor["phases"][presets[key]], "initial activity")
            item["preset"] = presets[key]
        elif key == plan["hot"]:
            item = tea_cycle(script, source, table, config["input"], item, sounds)
        elif key == plan["sleep"]:
            item = sleep_cycle(script, source, table, config["input"], item)
        elif "alternative" not in item:
            item["weights"] = weighted(script, source, table, config["input"], item["base"])
        else:
            _check(not _body(_code(script), "OnUpdate"), "passive alternate loop")
        rows[key] = item
    return plan
