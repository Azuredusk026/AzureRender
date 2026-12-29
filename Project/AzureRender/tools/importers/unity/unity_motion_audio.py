"""Compile typed interaction audio, model switches and conditional clip pools from Unity behaviours."""
from hashlib import sha256
from pathlib import Path
import re

from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members, number


def _one(matches, label):
    values = list(matches)
    if len(values) != 1:
        raise ValueError("Missing or ambiguous interaction audio " + label)
    return values[0]


def volume_map(source, sounds, gains):
    code = _code(source)
    body, fallback = _one(re.findall(r"GetVolume\(AmbientSeType\w+\)\{switch\(\w+\)\{(.*?)default:"
                                     r".*?return([\d.]+)f;\}\}", code), "volume switch")
    result = {}
    for group, field in re.findall(r"((?:caseAmbientSeType\.\w+:)+)return(\w+)Volume;", body):
        for key in re.findall(r"caseAmbientSeType\.(\w+):", group):
            if key in result or field not in gains:
                raise ValueError("Invalid sound volume " + key)
            result[key] = gains[field]
    if len(result) != body.count("caseAmbientSeType.") or not 0 <= float(fallback) <= 1:
        raise ValueError("Unresolved volume rule")
    return {key: result.get(key, float(fallback)) for key in sorted(sounds)}


def _model_rule(code, method):
    block = _body(code, method)
    single = re.fullmatch(r"Play\(AmbientSeType\.(\w+)\);", block)
    if single:
        return {"keys": [single[1]]}
    place = re.fullmatch(r"if\(_putPlaceType==PutPlaceType\.(\w+)\)\{Play\(AmbientSeType\.(\w+)\);\}"
                         r"else\{Play\(AmbientSeType\.(\w+)\);\}", block)
    if place:
        return {"keys": [place[2]], "place": place[1], "otherwise": place[3]}
    guard, lo, hi, cases = _one(re.findall(r"^if\((.*?)\)\{Play\(Random\.Range\((\d+),(\d+)\)switch"
                                           r"\{(.+?)\}\);\}$", block), method)
    arms = re.findall(r"(\d+)=>AmbientSeType\.(\w+),", cases)
    keys = [v for _, v in arms]
    if (not keys or [int(n) for n, _ in arms] != list(range(int(lo), int(hi))) or len(set(keys)) != len(keys)
            or guard != "&&".join(f"!IsPlaying(AmbientSeType.{key})" for key in keys)):
        raise ValueError("Invalid random audio switch")
    return {"keys": keys}


def model_switch(source, models):
    code = _code(source)
    body = _one(re.findall(r"switch\(_decorationService\.Current\w+Model\.Value\)\{([^{}]+)\}", code),
                "model switch")
    found = {}
    for group, method in re.findall(r"((?:caseDecorationService\.DecorationModelType\.\w+:)+)(\w+)\(\);break;", body):
        rule = _model_rule(code, method)
        for key in re.findall(r"DecorationModelType\.(\w+):", group):
            if key in found:
                raise ValueError("Repeated model case " + key)
            found[key] = rule
    entries = {row["key"]: row for row in models}
    if not found or found.keys()-entries.keys() or body.count("case") != len(found):
        raise ValueError("Unbound decoration model in audio selector")
    slot = _one({entries[key]["slot"] for key in found}, "model slot")
    default = re.findall(r"default:(\w+)\(\);break;", body)
    if default:
        fallback = _model_rule(code, _one(default, "model fallback"))
        for key, row in entries.items():
            if row["slot"] == slot:
                found.setdefault(key, fallback)
    elif any(row["key"] not in found for row in models if row["slot"] == slot):
        raise ValueError("Missing audio model")
    result = dict(slot=slot, models={str(entries[k]["id"]): v for k, v in found.items()})
    if any("place" in v for v in found.values()):
        places = list(enum_members(source, "PutPlaceType").values())
        fallback = _one(re.findall(r"returnPutPlaceType\.(\w+);", code), "place fallback")
        if fallback not in places or any(v.get("place", fallback) not in places for v in found.values()):
            raise ValueError("Unknown sound surface")
        result.update(places=places, fallback=fallback)
    if "voidStop(){" in code:
        keys = re.findall(r"Stop\(AmbientSeType\.(\w+)\);", _body(code, "Stop"))
        if set(keys) != {k for v in found.values() for k in v["keys"]}:
            raise ValueError("Model switch stop list differs from sounds")
        result["stop"] = keys
    return result


def drink_plan(source, table):
    code = _code(source)
    low, high, full = _one(re.findall(r"_drinkRemainAmount=UnityEngine.Random.Range\((\d+),(\d+)\);"
                                      r"if\(_drinkRemainAmount>=(\d+)\)\{ApplyFilledDrinkStateByLottery\(\);\}",
                                      code), "drink startup")
    seconds = _one(re.findall(r"_iceMeltEndTimeSeconds=Time.time\+([\d.]+)f;", code), "ice duration")
    field = _one(re.findall(r"LotteryIsColdDrinkPour\(\)\{returnProbabilityUtility.IsOccurredInPercent\("
                            r"_masterDataLoader.HeroineAIMasterData.LeaveChairData\.(\w+)\);", code), "drink weight")
    if (not 0 <= int(low) <= int(full) < int(high) <= 100 or not 0 < float(seconds) <= 86400
            or "boolShouldPlayIceSound(){returnShouldShowIce();}" not in code
            or "boolShouldShowIce(){if(_isColdDrink){return!HasIceMelted();}returnfalse;}" not in code
            or "boolHasIceMelted(){returnTime.time>=_iceMeltEndTimeSeconds;}" not in code
            or "if(_drinkRemainAmount>0){_drinkRemainAmount--;" not in code
            or f"if(_drinkRemainAmount<=0){{_drinkRemainAmount={full};ApplyHotDrinkPouredState();" not in code):
        raise ValueError("Unsupported beverage state")
    return dict(low=int(low), high=int(high), full=int(full), seconds=float(seconds),
                chance=number(table.get(field), "cold drink chance", 0, 100))


def handlers(source):
    code = _code(source)
    result = {}
    for name in re.findall(r"publicvoid(\w+)\(\)\{", code):
        body = _body(code, name)
        rule = {}
        if body.startswith("if(ShouldPlayIceSound()){") and body.endswith("}"):
            body = body[len("if(ShouldPlayIceSound()){"):-1]
            rule["ice"] = True
        if "_ambientSeService.Play(" in body:
            key = _one(re.findall(r"AmbientSeType(\w+)=AmbientSeType\.(\w+);_ambientSeService.Play\("
                                  r"newAmbientSeParam\{AmbientSeSound=(?:\1|AmbientSeType\.\2),IsAllowsDuplicate=false,"
                                  r"VolumeRate=_masterDataLoader.AmbientSEVolumeData.GetVolume\(\1\)\}\);", body), name)
            rule["keys"] = [key[1]]
        elif "_ambientSeService.Stop(" in body:
            key = _one(re.findall(r"(?:AmbientSeType\w+=|_ambientSeService.Stop\()AmbientSeType\.(\w+)", body), name)
            rule["stop"] = [key]
        elif m := re.fullmatch(r"PlayIceSound\(AmbientSeType\.(\w+)\);", body):
            rule.update(keys=[m[1]], ice=True)
        elif m := re.fullmatch(r"PlayRandomCupSound\((\w+),(\w+)\);", body):
            count, values = _one(re.findall(re.escape(m[2]) + r"=newAmbientSeType\[(\d+)\]\{([^}]+)\};", code), name)
            keys = re.findall(r"AmbientSeType\.(\w+)", values)
            if (len(keys) != int(count) or not keys or len(set(keys)) != len(keys)
                    or f"{m[1]}.Setup(0,{m[2]}.Length-1);" not in code
                    or "randomList.GetNext();randomList.UseNext();PlayAmbientSe(soundTypes[next]);" not in code):
                raise ValueError("Unbound sound rotation")
            rule.update(keys=keys, rotate=True)
        else:
            continue
        result[name] = rule
    return result


def audio_plan(index, catalog):
    spec = index.spec["motionAudio"]

    def source(name):
        path = (index.project.root / name).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(index.project.assets):
            raise ValueError("Expected interaction audio within Unity Assets")
        raw = index.project.read(path)
        index.inputs[index.project.relative(path)] = sha256(raw).hexdigest()
        return raw.decode("utf-8-sig")

    keys = {q["key"] for q in catalog["interaction"]}
    levels = volume_map(source(spec["volumes"]), keys, catalog["effectVolume"])
    controller = source(spec["controller"])
    code = _code(controller)
    rules = handlers(controller)
    classes = dict(re.findall(r"private(\w+)(_sound\w+)=new\1\(\);", code))
    for name, var in classes.items():
        selector = source(Path(spec["controller"]).with_name(name + ".cs"))
        switch = model_switch(selector, catalog["models"])
        if "stop" in switch:
            if not re.search(r"\.Current\w+Model.Subscribe\([^;]+Stop\(\);", _code(selector)):
                raise ValueError("Missing equipment change stop")
            play = _one(re.findall(r"void(\w+)\(\)\{" + var + r"\.Play\(\);\}", code), "model play")
            stop = _one(re.findall(r"void(\w+)\(\)\{" + var + r"\.Stop\(\);\}", code), "model stop")
            rules[play] = switch
            rules[stop] = {"stop": switch["stop"]}
        else:
            play, call = _one(re.findall(r"publicvoid(\w+)\(string(\w+)\)\{(\w+)\(\2\);\}", code),
                              "surface call")[::2]
            body = _body(code, call, r"string\w+")
            ice = _one(re.findall(var + r"\.Play\(\);if\(ShouldPlayIceSound\(\)\)\{(\w+)\(\);\}", body), call)
            if "TryParsePlaceType(" not in body or var+".ChangePutPlace(" not in body or not rules[ice]["ice"]:
                raise ValueError("Missing cup placement condition")
            rules[play] = dict(switch, overlay=ice)
    if not classes or not any("overlay" in r for r in rules.values()) or not any("models" in r and "stop" in r
                                                                                 for r in rules.values()):
        raise ValueError("Missing model interaction rules")
    obj = _code(source(spec["objects"]))
    for method, command in (("Drink", "consume"), ("PourDrinks", "hot")):
        event = _one(re.findall(r"void(\w+)\(\)\{_drinks\." + method + r"\(\);\}", obj), method)
        rules[event] = dict(change=command)
    linked = set()
    for rule in rules.values():
        linked.update(rule.get("stop", []))
        linked.update(rule.get("keys", []))
        for model in rule.get("models", {}).values():
            linked.update(model["keys"])
            if "otherwise" in model:
                linked.add(model["otherwise"])
    drinks = source(spec["drinks"])
    state = drink_plan(drinks, index.read("drinks"))
    extra = {}
    if spec.get("awaited"):
        from unity_awaited_audio import refill, sequences
        state["interval"] = refill(drinks, state["full"])
        if "boolIsHot(" in _code(drinks):
            from unity_activity_states import heat_seconds
            state["heat"] = heat_seconds(drinks, state["full"])
        chains, predicates = sequences(controller, rules, keys)
        linked.update(row["key"] for steps in chains.values() for row in steps)
        linked.update(key for query in predicates.values() for key in query["sounds"])
        extra = dict(sequences=chains, predicates=predicates)
    if not linked or linked-keys:
        raise ValueError("Unresolved interaction sounds " + str(sorted(linked-keys)))
    return dict(levels=levels, events=rules, sounds=sorted(linked), drink=state, **extra)
